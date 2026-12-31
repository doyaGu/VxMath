#include "VxFloat80Math.h"
#include "VxFPUControlWord.h"

#if defined(VX_MATH_USE_AVX2)
#include <immintrin.h>
#include <math.h>

void VxMatrixProduct4AVX2(VxMatrix &result, const VxMatrix &a, const VxMatrix &b) {
    const VxProductMode mode = VxGetProductMode();
    if (mode == VX_PRODUCT_SOFTWARE)
        return VxMatrixProduct4Float32(result, a, b);
    const __m256 b01 = _mm256_loadu_ps(b[0]);
    const __m256 b23 = _mm256_loadu_ps(b[2]);
    if (mode == VX_PRODUCT_BOUNDED) {
        const __m256i values[] = {_mm256_castps_si256(_mm256_loadu_ps(a[0])),
                                  _mm256_castps_si256(_mm256_loadu_ps(a[2])),
                                  _mm256_castps_si256(b01), _mm256_castps_si256(b23)};
        __m256i minimum = _mm256_set1_epi32(INT32_MAX);
        for (int i = 0; i < 4; ++i) {
            const __m256i key = _mm256_add_epi32(_mm256_slli_epi32(values[i], 1), _mm256_set1_epi32(INT32_MAX));
            minimum = _mm256_min_epi32(minimum, key);
        }
        const int limit = INT32_MIN + 2 * (int)VxProductMinimum - 1;
        const __m256i smallValues = _mm256_cmpgt_epi32(_mm256_set1_epi32(limit), minimum);
        if (_mm256_movemask_ps(_mm256_castsi256_ps(smallValues)))
            return VxMatrixProduct4Float32(result, a, b);
    }
    // Each half computes one row, with a rounding after every multiply
    // and add. Read both pairs before writing an aliased destination.
    const __m256 a0 = _mm256_broadcast_ps(reinterpret_cast<const __m128 *>(&a[0]));
    const __m256 a1 = _mm256_broadcast_ps(reinterpret_cast<const __m128 *>(&a[1]));
    const __m256 a2 = _mm256_broadcast_ps(reinterpret_cast<const __m128 *>(&a[2]));
    const __m256 a3 = _mm256_broadcast_ps(reinterpret_cast<const __m128 *>(&a[3]));
    __m256 rows[2];
    for (int i = 0; i < 2; ++i) {
        const __m256 row = i ? b23 : b01;
        const __m256 x = _mm256_mul_ps(a0, _mm256_permute_ps(row, 0));
        const __m256 y = _mm256_mul_ps(a1, _mm256_permute_ps(row, 0x55));
        const __m256 z = _mm256_mul_ps(a2, _mm256_permute_ps(row, 0xaa));
        const __m256 w = _mm256_mul_ps(a3, _mm256_permute_ps(row, 0xff));
        rows[i] = _mm256_add_ps(_mm256_add_ps(z, w), _mm256_add_ps(x, y));
    }
    if (_mm256_movemask_ps(_mm256_cmp_ps(rows[0], rows[1], _CMP_UNORD_Q)))
        return VxMatrixProduct4Float32(result, a, b);
    _mm256_storeu_ps(result[0], rows[0]);
    _mm256_storeu_ps(result[2], rows[1]);
}

static VX_SIMD_INLINE bool VxBoxCornersWide(VxVector *p, const VxBbox &box, const VxMatrix &m, unsigned precision) {
    // Max precedes Min. The two overlapping loads stay within the six floats.
    const __m128 high = _mm_loadu_ps(&box.Max.x);
    const __m128 tail = _mm_loadu_ps(&box.Max.z);
    const __m128 low = _mm_shuffle_ps(tail, tail, _MM_SHUFFLE(0, 3, 2, 1));
    const __m256 ab = _mm256_loadu_ps(m[0]), ct = _mm256_loadu_ps(m[2]);
    // Taking the absolute value after removing the sign folds large
    // exponents onto small ones. This accepts zero and [2^-39, 2^41].
    const __m256 rows[] = {ab, ct, _mm256_set_m128(high, low)};
    __m256i minimum = _mm256_set1_epi32(INT32_MAX);
    for (int i = 0; i < 3; ++i) {
        const __m256i bits = _mm256_slli_epi32(_mm256_castps_si256(rows[i]), 1);
        const __m256i key = _mm256_add_epi32(_mm256_abs_epi32(bits), _mm256_set1_epi32(INT32_MAX));
        minimum = _mm256_min_epi32(minimum, key);
    }
    const int limit = INT32_MIN + 2 * (int)VxProductMinimum - 1;
    const __m256i outside = _mm256_cmpgt_epi32(_mm256_set1_epi32(limit), minimum);
    if (_mm256_movemask_ps(_mm256_castsi256_ps(outside)))
        return false;

    const __m128 a = _mm256_castps256_ps128(ab), b = _mm256_extractf128_ps(ab, 1);
    const __m128 c = _mm256_castps256_ps128(ct), t = _mm256_extractf128_ps(ct, 1);
    const __m128 base = _mm_add_ps(VxTransformXYZ(a, b, c, &box.Min), t);
    if (precision == 0) {
        VxBoxCorners24(p, base, _mm_sub_ps(high, low), a, b, c);
        return true;
    }
    const __m256d size = _mm256_sub_pd(_mm256_cvtps_pd(high), _mm256_cvtps_pd(low));
    const __m256d x = _mm256_mul_pd(_mm256_cvtps_pd(a), _mm256_permute4x64_pd(size, 0));
    const __m256d y = _mm256_mul_pd(_mm256_cvtps_pd(b), _mm256_permute4x64_pd(size, 0x55));
    const __m256d z = _mm256_mul_pd(_mm256_cvtps_pd(c), _mm256_permute4x64_pd(size, 0xaa));
    const double product = _mm_cvtsd_f64(_mm256_castpd256_pd128(x));
    const double first = product + _mm_cvtss_f32(base);
    if (precision != 0x200) {
        // Binary64 has 29 extra bits. Shifting by three maps each float
        // midpoint to INT32_MIN in the low word. At most four ulps of
        // product error, amplified by at most 128 at the first corner,
        // fit within 1024 ulps including the final addition.
        const int margin = 1024;
        const __m256d sum = _mm256_blend_pd(x, _mm256_castpd128_pd256(_mm_set_sd(first)), 1);
        const __m256d edges[] = {sum, y, z};
        __m256i nearest = _mm256_set1_epi32(INT32_MAX);
        for (int i = 0; i < 3; ++i) {
            const __m256i bits = _mm256_castpd_si256(edges[i]);
            const __m256i biased = _mm256_add_epi32(bits, _mm256_set1_epi32(margin));
            nearest = _mm256_min_epi32(nearest, _mm256_slli_epi32(biased, 3));
        }
        // Inspect just the low words of X, Y and Z. Retry uncertain
        // products and severe cancellation with the tighter SSE2 bounds.
        const int limit = INT32_MIN + (2 * margin << 3) + 1;
        const __m256i midpoints = _mm256_cmpgt_epi32(_mm256_set1_epi32(limit), nearest);
        if (_mm256_movemask_ps(_mm256_castsi256_ps(midpoints)) & 0x15)
            return false;
        if (fabs(product) > 128.0 * fabs(first) && !(first == 0 && (box.Max.x == 0 || box.Min.x == 0)))
            return false;
    }
    const __m128 opposite = _mm_move_ss(_mm_add_ps(base, _mm256_cvtpd_ps(x)), _mm_set_ss((float)first));
    VxBoxFace(p, base, _mm256_cvtpd_ps(y), _mm256_cvtpd_ps(z));
    VxBoxFace(p + 4, opposite, _mm256_cvtpd_ps(y), _mm256_cvtpd_ps(z));
    return true;
}

void VxBoxCornersAVX2(const VxBbox &box, VxVector *p, const VxMatrix &m) {
    const XWORD word = VxGetFPUControlWord();
    const VxProductMode mode = VxGetProductMode();
    if (mode == VX_PRODUCT_SOFTWARE || (word & 0x0c00) || !VxBoxCornersWide(p, box, m, word & 0x0300))
        VxTransformBox(p, box, m, word, mode);
}
#endif // VX_MATH_USE_AVX2
