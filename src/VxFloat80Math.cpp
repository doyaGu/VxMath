#include "VxBbox.h"
#include "VxMatrix.h"
#include "VxFPUControlWord.h"
#include "VxFloatRounding.h"
#include "VxSIMD.h"

#include <libx87/x87.h>
#include <float.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

// The original SIMD instructions round to nearest independently of the x87
// control word. When flushing is enabled, only bounded products are safe.
enum VxProductMode {
    VX_PRODUCT_SOFTWARE,
    VX_PRODUCT_BOUNDED,
    VX_PRODUCT_HARDWARE
};

static VX_SIMD_INLINE VxProductMode VxGetProductMode() {
#if FLT_EVAL_METHOD != 0 || defined(__FAST_MATH__) || (defined(_M_IX86) && _M_IX86_FP < 2)
    return VX_PRODUCT_SOFTWARE;
#elif X87_CERT_NEON || defined(_M_ARM64EC)
#if defined(_MSC_VER)
    const uint64_t control = (uint64_t)_ReadStatusReg(ARM64_FPCR);
#else
    uint64_t control;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(control));
#endif
    if (control & 0x00c00002u) // RMode, AH
        return VX_PRODUCT_SOFTWARE;
    return control & 0x01000001u ? VX_PRODUCT_BOUNDED : VX_PRODUCT_HARDWARE; // FZ, FIZ
#elif X87_CERT_SSE2 && !defined(__wasm__)
    const unsigned control = _mm_getcsr();
    if (control & _MM_ROUND_MASK)
        return VX_PRODUCT_SOFTWARE;
    return control & 0x8040u ? VX_PRODUCT_BOUNDED : VX_PRODUCT_HARDWARE; // FTZ, DAZ
#else
    return x87_cert_round_nearest() ? VX_PRODUCT_HARDWARE : VX_PRODUCT_SOFTWARE;
#endif
}

static inline bool VxUseHardwareRounding() {
    return VxGetProductMode() != VX_PRODUCT_SOFTWARE;
}

// Inspect the encoding even when the host treats subnormals as zero.
static inline uint32_t VxFloatMagnitudeBits(float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits & 0x7fffffffu;
}

// At or above 2^-39 every float is a multiple of 2^-62. Products and
// every partial sum are multiples of 2^-124, including after cancellation.
// Consequently neither input nor result flushing can change these operations.
static const uint32_t VxProductMinimum = 0x2c000000u;

static inline bool VxProductOperand(float value) {
    const uint32_t bits = VxFloatMagnitudeBits(value);
    return !bits || (bits >= VxProductMinimum && bits < 0x7f800000u);
}

static inline bool VxProductOperands(const VxVector &v) {
    return VxProductOperand(v.x) && VxProductOperand(v.y) && VxProductOperand(v.z);
}

// These entry points return only values. Decode the caller's control word once
// and use the stateless software operations throughout the expression.
static x87_float80_t VxExtendedProduct(x87_ctx_t context, float first, float second) {
#if defined(VX_SIMD_X86) && defined(VX_SIMD_SSE2) && !defined(VX_SIMD_USE_SIMDE)
    // Two normal binary32 values have an exact binary64 product (at most
    // 48 bits). Keep denormals, exceptions and 24-bit rounding in libx87.
    if (context.prec != X87_PREC_24) {
        uint32_t a, b;
        memcpy(&a, &first, sizeof(a));
        memcpy(&b, &second, sizeof(b));
        if (((a >> 23) & 255u) - 1u < 254u && ((b >> 23) & 255u) - 1u < 254u)
            return x87_from_f64(double(first) * double(second));
    }
#endif
    return x87_mul(context, x87_from_f32(first), x87_from_f32(second));
}

static x87_float80_t VxExtendedLength(x87_ctx_t math, const VxVector &axis) {
    const x87_float80_t x = VxExtendedProduct(math, axis.x, axis.x);
    const x87_float80_t y = VxExtendedProduct(math, axis.y, axis.y);
    const x87_float80_t z = VxExtendedProduct(math, axis.z, axis.z);
    return x87_sqrt(math, x87_round_f32(math, x87_add(math, x87_add(math, x, y), z)));
}

// The stored square of the length, from binary64 with a bound on its distance from the x87's sum. False when not certain.
static bool VxSquareLengthCertified(const VxVector &axis, float &square) {
    if (!VxProductOperands(axis))
        return false;
    const double sum = double(axis.x) * axis.x + double(axis.y) * axis.y + double(axis.z) * axis.z;
    if (!(sum <= X87_CERT_F32_MAX) || !VxRoundsToFloat(sum, 6 * X87_CERT_U53_GUARD * sum))
        return false;
    square = (float)sum;
    return true;
}

static float VxVectorLength(const VxVector &axis, bool storeRoot) {
    const x87_ctx_t math = x87_ctx_from_cw(VxGetFPUControlWord());
    float square;
    if (math.fast_64rn && VxUseHardwareRounding() && VxSquareLengthCertified(axis, square))
        return sqrtf(square);
    const x87_float80_t root = VxExtendedLength(math, axis);
    return x87_to_f32(math, storeRoot ? x87_round_f64(math, root) : root);
}

float Magnitude(const VxVector &axis) {
    return VxVectorLength(axis, false);
}

float Vx3DVectorLength(const VxVector &axis) {
    return VxVectorLength(axis, true);
}

static VxVector VxScaleVector(x87_ctx_t math, const VxVector &v, float scale, bool hardware) {
    if (hardware && VxProductOperand(scale) && VxProductOperands(v))
        return VxVector(v.x * scale, v.y * scale, v.z * scale);
    return VxVector(x87_to_f32(math, VxExtendedProduct(math, v.x, scale)),
                    x87_to_f32(math, VxExtendedProduct(math, v.y, scale)),
                    x87_to_f32(math, VxExtendedProduct(math, v.z, scale)));
}

static VxVector VxUnitVector(x87_ctx_t math, const VxVector &axis, bool storeRoot, bool hardware) {
    float square;
    if (hardware && VxSquareLengthCertified(axis, square) && square > 0) {
        const double quotient = 1.0 / sqrt(double(square));
        // Nonzero components are at least 2^-39 and the checked square
        // is below 2^114, so scaling by its reciprocal root stays normal.
        if (VxRoundsToFloat(quotient, 6 * X87_CERT_U53_GUARD * quotient)) {
            const float scale = (float)quotient;
            return VxVector(axis.x * scale, axis.y * scale, axis.z * scale);
        }
    }
    const x87_float80_t root = VxExtendedLength(math, axis);
    const x87_float80_t length = storeRoot ? x87_round_f64(math, root) : root;
    const float inverse = x87_to_f32(math, x87_div(math, x87_from_f32(1.0f), length));
    return VxScaleVector(math, axis, inverse, hardware);
}

const VxVector Normalize(const VxVector &input) {
    const x87_ctx_t math = x87_ctx_from_cw(VxGetFPUControlWord());
    return VxUnitVector(math, input, false, math.fast_64rn && VxUseHardwareRounding());
}

VxVector Vx3DNormalizeVector(const VxVector &v, float scale) {
    const x87_ctx_t math = x87_ctx_from_cw(VxGetFPUControlWord());
    const bool hardware = math.fast_64rn && VxUseHardwareRounding();
    return VxScaleVector(math, VxUnitVector(math, v, true, hardware), scale, hardware);
}

static float VxProductDifference(x87_ctx_t math, bool hardware, float a, float b, float c, float d) {
    if (hardware) {
        // Each binary32 product is exact in binary64. Only the subtraction can round.
        const double difference = double(a) * b - double(c) * d;
        if (VxRoundsToFloat(difference, 4 * X87_CERT_U53_GUARD * fabs(difference)))
            return (float)difference;
    }
    return x87_to_f32(math, x87_sub(math, VxExtendedProduct(math, a, b), VxExtendedProduct(math, c, d)));
}

VxVector Vx3DCrossProduct(const VxVector &a, const VxVector &b) {
    const x87_ctx_t math = x87_ctx_from_cw(VxGetFPUControlWord());
    const bool hardware = math.fast_64rn && VxUseHardwareRounding() &&
                          VxProductOperands(a) && VxProductOperands(b);
    return VxVector(VxProductDifference(math, hardware, a.y, b.z, a.z, b.y),
                    VxProductDifference(math, hardware, a.z, b.x, a.x, b.z),
                    VxProductDifference(math, hardware, a.x, b.y, a.y, b.x));
}

#if defined(VX_SIMD_SSE)
// Dropping the sign and subtracting one maps both zeros to UINT_MAX.
// Bias that unsigned range by INT32_MIN for the SSE2 signed comparison.
static inline __m128i VxProductMask(__m128 value) {
    const __m128i bits = _mm_castps_si128(value);
    const __m128i key = _mm_add_epi32(_mm_slli_epi32(bits, 1), _mm_set1_epi32(INT32_MAX));
    const int limit = INT32_MIN + 2 * (int)VxProductMinimum - 2;
    return _mm_cmpgt_epi32(key, _mm_set1_epi32(limit));
}

static inline __m128i VxProductMask(const VxMatrix &m, bool translate) {
    const __m128i xy = _mm_and_si128(VxProductMask(_mm_loadu_ps(m[0])), VxProductMask(_mm_loadu_ps(m[1])));
    const __m128i z = VxProductMask(_mm_loadu_ps(m[2]));
    return _mm_and_si128(xy, translate ? _mm_and_si128(z, VxProductMask(_mm_loadu_ps(m[3]))) : z);
}

static inline bool VxProductOperands(const VxMatrix &a, const VxMatrix &b) {
    const __m128i mask = _mm_and_si128(VxProductMask(a, true), VxProductMask(b, true));
    return _mm_movemask_ps(_mm_castsi128_ps(mask)) == 15;
}
#endif

template <bool full>
static X87_CERT_COLD_NOINLINE void VxMultiplyMatrixFloat32(VxMatrix &result, const VxMatrix &a, const VxMatrix &b) {
    VxMatrix out;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) {
            // The operand order selects the NaN that the original returns.
            const float x = x87_multiply_float(b[r][0], a[0][c]);
            const float y = x87_multiply_float(b[r][1], a[1][c]);
            const float z = x87_multiply_float(b[r][2], a[2][c]);
            const float xy = !full && r == 2 ? x87_add_float(y, x) : x87_add_float(x, y);
            if (full) {
                const float w = x87_multiply_float(b[r][3], a[3][c]);
                out[r][c] = x87_add_float(x87_add_float(z, w), xy);
            } else {
                out[r][c] = r == 3 ? x87_add_float(x87_add_float(z, a[3][c]), xy) : x87_add_float(xy, z);
            }
        }
    if (!full)
        out[3][3] = 1;
    result = out;
}

static void VxMultiplyMatrixInPlace(VxMatrix &result, const VxMatrix &a, const VxMatrix &b) {
    VxMatrix out;
    const x87_ctx_t math = x87_ctx_from_cw(VxGetFPUControlWord());
    // The original alias branch uses x87 and a different summation order.
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 3; ++c) {
            const x87_float80_t x = VxExtendedProduct(math, a[0][c], b[r][0]);
            const x87_float80_t y = VxExtendedProduct(math, a[1][c], b[r][1]);
            const x87_float80_t z = VxExtendedProduct(math, a[2][c], b[r][2]);
            x87_float80_t sum;
            if (r == 0 && c == 0)
                sum = x87_add(math, x87_add(math, z, x), y);
            else if ((r == 0 && c != 0) || (r != 0 && c == 0))
                sum = x87_add(math, x87_add(math, y, z), x);
            else
                sum = x87_add(math, x87_add(math, x, z), y);
            if (r == 3)
                sum = x87_add(math, sum, x87_from_f32(a[3][c]));
            out[r][c] = x87_to_f32(math, sum);
        }
    out[0][3] = out[1][3] = out[2][3] = 0;
    out[3][3] = 1;
    result = out;
}

template <bool full>
static VX_SIMD_INLINE void VxMultiplyMatrix(VxMatrix &result, const VxMatrix &a, const VxMatrix &b) {
#if defined(VX_SIMD_SSE)
    const VxProductMode mode = VxGetProductMode();
    if (mode != VX_PRODUCT_SOFTWARE && (mode == VX_PRODUCT_HARDWARE || VxProductOperands(a, b)) &&
        VxSIMDMatrixProduct<full>(result, a, b))
        return;
#endif
    VxMultiplyMatrixFloat32<full>(result, a, b);
}

void Vx3DMultiplyMatrix(VxMatrix &result, const VxMatrix &a, const VxMatrix &b) {
    if (&result == &a || &result == &b)
        VxMultiplyMatrixInPlace(result, a, b);
    else
        VxMultiplyMatrix<false>(result, a, b);
}

void Vx3DMultiplyMatrix4(VxMatrix &result, const VxMatrix &a, const VxMatrix &b) {
    VxMultiplyMatrix<true>(result, a, b);
}

#if defined(VX_SIMD_SSE)
static inline __m128i VxProductMask(const VxVector &v) {
    // Load the three coordinates without reading beyond the vector.
    const __m128 yz = _mm_castsi128_ps(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(&v.y)));
    const __m128 yzx = _mm_movelh_ps(yz, _mm_set_ss(v.x));
    return VxProductMask(yzx);
}

static inline bool VxTransformOperands(const VxMatrix &m, const VxVector &v, bool translate) {
    const __m128i mask = _mm_and_si128(VxProductMask(m, translate), VxProductMask(v));
    return (_mm_movemask_ps(_mm_castsi128_ps(mask)) & 7) == 7;
}

// Never evaluate the fourth column. It can contain a signaling NaN.
static inline __m128 VxTransformRow(const float *row) {
    const __m128 value = _mm_loadu_ps(row);
    return _mm_shuffle_ps(value, value, _MM_SHUFFLE(0, 2, 1, 0));
}

static VX_SIMD_INLINE __m128 VxTransformXYZ(__m128 a, __m128 b, __m128 c, const VxVector *in) {
    const __m128 x = _mm_mul_ps(a, _mm_set1_ps(in->x));
    const __m128 y = _mm_mul_ps(b, _mm_set1_ps(in->y));
    const __m128 z = _mm_mul_ps(c, _mm_set1_ps(in->z));
    return _mm_add_ps(_mm_add_ps(x, y), z);
}
#endif

// Finish reading the input before writing an aliased vector. Directions
// omit the final addition even for zero translations to preserve -0.
static X87_CERT_COLD_NOINLINE void VxTransformVectorFloat32(VxVector *out, const VxMatrix &m, const VxVector *in, bool translate) {
    VxVector result;
    for (int c = 0; c < 3; ++c) {
        const float x = x87_multiply_float(m[0][c], in->x);
        const float y = x87_multiply_float(m[1][c], in->y);
        const float z = x87_multiply_float(m[2][c], in->z);
        const float sum = x87_add_float(x87_add_float(x, y), z);
        result[c] = translate ? x87_add_float(sum, m[3][c]) : sum;
    }
    *out = result;
}

static VX_SIMD_INLINE void VxTransformVector(VxVector *out, const VxMatrix &m, const VxVector *in, bool translate,
                                             VxProductMode mode) {
#if defined(VX_SIMD_SSE)
    if (mode != VX_PRODUCT_SOFTWARE && (mode == VX_PRODUCT_HARDWARE || VxTransformOperands(m, *in, translate))) {
        const __m128 sum = VxTransformXYZ(VxTransformRow(m[0]), VxTransformRow(m[1]), VxTransformRow(m[2]), in);
        const __m128 result = translate ? _mm_add_ps(sum, VxTransformRow(m[3])) : sum;
        if (!_mm_movemask_ps(_mm_cmpunord_ps(result, result))) {
            VxSIMDStoreFloat3(&out->x, result);
            return;
        }
    }
#else
    (void)mode;
#endif
    VxTransformVectorFloat32(out, m, in, translate);
}

void Vx3DRotateVector(VxVector *out, const VxMatrix &m, const VxVector *in) {
    VxTransformVector(out, m, in, false, VxGetProductMode());
}

void Vx3DMultiplyMatrixVector(VxVector *out, const VxMatrix &m, const VxVector *in) {
    VxTransformVector(out, m, in, true, VxGetProductMode());
}

// FLD quiets a signaling NaN. A memory operand of FSUB, FMUL or FADD
// retains its signaling bit until the arithmetic instruction.
static x87_float80_t VxBoxOperand(float value) {
    x87_float80_t operand = x87_from_f32(value);
    const uint32_t magnitude = VxFloatMagnitudeBits(value);
    if (magnitude > 0x7f800000u && magnitude < 0x7fc00000u)
        operand.sig &= ~(UINT64_C(1) << 62);
    return operand;
}

static X87_CERT_COLD_NOINLINE void VxBoxCornersExtended(VxVector *p, const VxBbox &box,
                                                        const VxMatrix &m, x87_ctx_t math) {
    x87_float80_t size[3];
    for (int i = 0; i < 3; ++i)
        size[i] = x87_sub(math, x87_from_f32(box.Max[i]), VxBoxOperand(box.Min[i]));
    for (int i = 0; i < 3; ++i) {
        // Only the first component of the X edge stays in its register.
        x87_float80_t x = x87_mul(math, size[0], VxBoxOperand(m[0][i]));
        if (i != 0)
            x = x87_round_f32(math, x);
        const x87_float80_t y = x87_round_f32(math, x87_mul(math, size[1], VxBoxOperand(m[1][i])));
        const x87_float80_t z = x87_round_f32(math, x87_mul(math, size[2], VxBoxOperand(m[2][i])));
        p[4][i] = x87_to_f32(math, x87_add(math, x, VxBoxOperand(p[0][i])));
        for (int j = 0; j < 8; j += 4) {
            const x87_float80_t base = VxBoxOperand(p[j][i]);
            p[j + 1][i] = x87_to_f32(math, x87_add(math, z, base));
            p[j + 2][i] = x87_to_f32(math, x87_add(math, y, base));
            p[j + 3][i] = x87_to_f32(math, x87_add(math, y, x87_from_f32(p[j + 1][i])));
        }
    }
}

#if defined(VX_SIMD_SSE2)
// The extents and products must fit the float exponent range even at
// 24-bit precision. A nonzero difference is at least 2^-62 here.
static inline __m128i VxBoxRange(__m128 a, __m128 b) {
    const __m128i x = _mm_slli_epi32(_mm_castps_si128(a), 1);
    const __m128i y = _mm_slli_epi32(_mm_castps_si128(b), 1);
    // Check eight magnitudes at once. Saturating the full encodings for
    // the zero test keeps even the smallest subnormal distinct from zero.
    const __m128i bits = _mm_packs_epi32(_mm_srli_epi32(x, 17), _mm_srli_epi32(y, 17));
    const __m128i zero = _mm_cmpeq_epi16(_mm_packs_epi32(x, y), _mm_setzero_si128());
    const int minimum = VxProductMinimum >> 16;
    const int limit = 0x5d80; // 2^60
    const __m128i offset = _mm_add_epi16(bits, _mm_set1_epi16(-INT16_MIN - minimum));
    return _mm_or_si128(zero, _mm_cmplt_epi16(offset, _mm_set1_epi16(INT16_MIN + limit - minimum)));
}

// A double has 29 more significand bits than a float. The two
// rounded operations differ from the extended product by less than
// four double ulps. Only products close to a float midpoint need a retry.
static inline __m128i VxBoxMidpoints(__m128d a, __m128d b) {
    const __m128i low = _mm_castps_si128(_mm_shuffle_ps(_mm_castpd_ps(a), _mm_castpd_ps(b), _MM_SHUFFLE(2, 0, 2, 0)));
    const __m128i distance = _mm_sub_epi32(low, _mm_set1_epi32(0x10000000 - 4));
    return _mm_cmplt_epi32(_mm_and_si128(distance, _mm_set1_epi32(0x1fffffff)), _mm_set1_epi32(9));
}

// Cancellation at point 4 does not affect any of the stored products.
static X87_CERT_COLD_NOINLINE float VxBoxFirstX(const VxBbox &box, const VxMatrix &m, float base, x87_ctx_t math) {
    const x87_float80_t dx = x87_sub(math, x87_from_f32(box.Max.x), x87_from_f32(box.Min.x));
    const x87_float80_t x = x87_mul(math, dx, x87_from_f32(m[0][0]));
    return x87_to_f32(math, x87_add(math, x, x87_from_f32(base)));
}

static bool VxBoxCorners(VxVector *p, const VxBbox &box, const VxMatrix &m, x87_ctx_t math) {
    const __m128 low = VxSIMDLoadFloat3(&box.Min.x), high = VxSIMDLoadFloat3(&box.Max.x);
    const __m128 a = _mm_loadu_ps(m[0]), b = _mm_loadu_ps(m[1]);
    const __m128 c = _mm_loadu_ps(m[2]), t = _mm_loadu_ps(m[3]);
    const __m128i rows = _mm_and_si128(VxBoxRange(a, b), VxBoxRange(c, t));
    const __m128i valid = _mm_and_si128(VxBoxRange(low, high), rows);
    if (_mm_movemask_epi8(valid) != 0xffff)
        return false;

    const __m128 base = _mm_add_ps(VxTransformXYZ(a, b, c, &box.Min), t);
    __m128 opposite, y, z;
    if (math.prec == X87_PREC_24) {
        const __m128 size = _mm_sub_ps(high, low);
        opposite = _mm_add_ps(base, _mm_mul_ps(a, _mm_shuffle_ps(size, size, 0)));
        y = _mm_mul_ps(b, _mm_shuffle_ps(size, size, 0x55));
        z = _mm_mul_ps(c, _mm_shuffle_ps(size, size, 0xaa));
    } else {
        // Pair the eight stored products. The X coordinate of point 4
        // also needs an absolute error bound in case the terms cancel.
        const double dx = double(box.Max.x) - box.Min.x;
        const double dy = double(box.Max.y) - box.Min.y;
        const double dz = double(box.Max.z) - box.Min.z;
        const double product = dx * m[0][0];
        double first = product + _mm_cvtss_f32(base);
        const __m128d xTail = _mm_mul_pd(_mm_set1_pd(dx), _mm_cvtps_pd(_mm_shuffle_ps(a, a, _MM_SHUFFLE(0, 0, 2, 1))));
        const __m128d yHead = _mm_mul_pd(_mm_set1_pd(dy), _mm_cvtps_pd(b));
        const __m128d zHead = _mm_mul_pd(_mm_set1_pd(dz), _mm_cvtps_pd(c));
        const __m128d tails = _mm_mul_pd(_mm_set_pd(dz, dy), _mm_cvtps_pd(_mm_unpackhi_ps(b, c)));
        if (math.fast_64rn) {
            const __m128i midpoints = _mm_or_si128(VxBoxMidpoints(xTail, yHead), VxBoxMidpoints(zHead, tails));
            const double error = 4 * X87_CERT_U53_GUARD * (fabs(product) + fabs(first));
            if (_mm_movemask_epi8(midpoints))
                return false;
            // With a zero endpoint the product fits in 48 bits, so a
            // cancellation to zero here is exact at either precision.
            if (!VxRoundsToFloat(first, error) && !(first == 0 && (box.Max.x == 0 || box.Min.x == 0)))
                first = VxBoxFirstX(box, m, _mm_cvtss_f32(base), math);
        }
        const __m128 x = _mm_cvtpd_ps(xTail);
        const __m128 yz = _mm_cvtpd_ps(tails);
        opposite = _mm_move_ss(_mm_add_ps(base, _mm_shuffle_ps(x, x, _MM_SHUFFLE(2, 1, 0, 2))), _mm_set_ss((float)first));
        y = _mm_movelh_ps(_mm_cvtpd_ps(yHead), yz);
        z = _mm_shuffle_ps(_mm_cvtpd_ps(zHead), yz, _MM_SHUFFLE(1, 1, 1, 0));
    }
    VxBoxFace(p, base, y, z);
    VxBoxFace(p + 4, opposite, y, z);
    return true;
}
#endif

void VxBbox::TransformTo(VxVector *p, const VxMatrix &m) const {
    const VxProductMode mode = VxGetProductMode();
    const x87_ctx_t math = x87_ctx_from_cw(VxGetFPUControlWord());
#if defined(VX_SIMD_SSE2)
    if (mode != VX_PRODUCT_SOFTWARE && math.round == X87_ROUND_NEAREST && VxBoxCorners(p, *this, m, math))
        return;
#endif
    VxTransformVector(p, m, &Min, true, mode);
    VxBoxCornersExtended(p, *this, m, math);
}

// The original batches multiply the vector first. Translation is added
// after Y for XYZ and after X for XYZW. The last term is always Z.
template <bool translate, int columns>
static void VxTransformBatchElement(char *dst, const VxMatrix &m, const VxVector &v) {
    float result[columns];
    for (int c = 0; c < columns; ++c) {
        const float x = x87_multiply_float(v.x, m[0][c]);
        const float y = x87_multiply_float(v.y, m[1][c]);
        const float z = x87_multiply_float(v.z, m[2][c]);
        float sum = x87_add_float(columns == 4 ? x87_add_float(x, m[3][c]) : x, y);
        if (translate && columns == 3)
            sum = x87_add_float(sum, m[3][c]);
        result[c] = x87_add_float(sum, z);
    }
    memcpy(dst, result, sizeof(result));
}

template <bool translate, int columns>
static void VxTransformBatch(char *dst, const VxMatrix &m, const char *src, int count,
                             ptrdiff_t dstStride, ptrdiff_t srcStride) {
    if (count <= 0) return;
    VxProductMode mode = VxGetProductMode();
#if defined(VX_SIMD_SSE)
    const int mask = (1 << columns) - 1;
    if (mode == VX_PRODUCT_BOUNDED && (_mm_movemask_ps(_mm_castsi128_ps(VxProductMask(m, translate))) & mask) != mask)
        mode = VX_PRODUCT_SOFTWARE;
    const __m128 a = columns == 4 ? _mm_loadu_ps(m[0]) : VxTransformRow(m[0]);
    const __m128 b = columns == 4 ? _mm_loadu_ps(m[1]) : VxTransformRow(m[1]);
    const __m128 c = columns == 4 ? _mm_loadu_ps(m[2]) : VxTransformRow(m[2]);
    const __m128 t = !translate ? _mm_setzero_ps() : (columns == 4 ? _mm_loadu_ps(m[3]) : VxTransformRow(m[3]));
#else
    if (mode == VX_PRODUCT_BOUNDED) {
        for (int r = 0; r < (translate ? 4 : 3); ++r)
            for (int c = 0; c < columns; ++c)
                if (!VxProductOperand(m[r][c]))
                    mode = VX_PRODUCT_SOFTWARE;
    }
#endif
    for (;;) {
        const VxVector &v = *reinterpret_cast<const VxVector *>(src);
#if defined(VX_SIMD_SSE)
        bool hardware = mode == VX_PRODUCT_HARDWARE ||
                        (mode == VX_PRODUCT_BOUNDED && _mm_movemask_ps(_mm_castsi128_ps(VxProductMask(v))) == 15);
        if (hardware) {
            const __m128 x = _mm_mul_ps(_mm_set1_ps(v.x), a);
            const __m128 y = _mm_mul_ps(_mm_set1_ps(v.y), b);
            const __m128 z = _mm_mul_ps(_mm_set1_ps(v.z), c);
            __m128 sum = _mm_add_ps(columns == 4 ? _mm_add_ps(x, t) : x, y);
            if (translate && columns == 3)
                sum = _mm_add_ps(sum, t);
            sum = _mm_add_ps(sum, z);
            hardware = !_mm_movemask_ps(_mm_cmpunord_ps(sum, sum));
            if (hardware) {
                if (columns == 4)
                    VxSIMDStoreFloat4(reinterpret_cast<float *>(dst), sum);
                else
                    VxSIMDStoreFloat3(reinterpret_cast<float *>(dst), sum);
            }
        }
#else
        bool hardware = mode == VX_PRODUCT_HARDWARE || (mode == VX_PRODUCT_BOUNDED && VxProductOperands(v));
        if (hardware) {
            float result[columns];
            for (int c = 0; c < columns; ++c) {
                const float x = v.x * m[0][c], y = v.y * m[1][c], z = v.z * m[2][c];
                float sum = (columns == 4 ? x + m[3][c] : x) + y;
                if (translate && columns == 3)
                    sum += m[3][c];
                result[c] = sum + z;
                if (VxFloatMagnitudeBits(result[c]) > 0x7f800000u)
                    hardware = false;
            }
            if (hardware)
                memcpy(dst, result, sizeof(result));
        }
#endif
        if (!hardware)
            VxTransformBatchElement<translate, columns>(dst, m, v);
        if (--count == 0) return;
        src += srcStride;
        dst += dstStride;
    }
}

void Vx3DMultiplyMatrixVectorMany(VxVector *out, const VxMatrix &m, const VxVector *in, int count, int stride) {
    VxTransformBatch<true, 3>(reinterpret_cast<char *>(out), m, reinterpret_cast<const char *>(in),
                              count, stride, stride);
}

void Vx3DRotateVectorMany(VxVector *out, const VxMatrix &m, const VxVector *in, int count, int stride) {
    VxTransformBatch<false, 3>(reinterpret_cast<char *>(out), m, reinterpret_cast<const char *>(in),
                               count, stride, stride);
}

void Vx3DMultiplyMatrixVectorStrided(VxStridedData *dst, VxStridedData *src, const VxMatrix &m, int count) {
    if (count <= 0 || !dst || !src || !dst->Ptr || !src->Ptr) return;
    VxTransformBatch<true, 3>(static_cast<char *>(dst->Ptr), m, static_cast<const char *>(src->Ptr),
                              count, dst->Stride, src->Stride);
}

void Vx3DMultiplyMatrixVector4Strided(VxStridedData *dst, VxStridedData *src, const VxMatrix &m, int count) {
    if (count <= 0 || !dst || !src || !dst->Ptr || !src->Ptr) return;
    VxTransformBatch<true, 4>(static_cast<char *>(dst->Ptr), m, static_cast<const char *>(src->Ptr),
                              count, dst->Stride, src->Stride);
}

void Vx3DRotateVectorStrided(VxStridedData *dst, VxStridedData *src, const VxMatrix &m, int count) {
    if (count <= 0 || !dst || !src || !dst->Ptr || !src->Ptr) return;
    VxTransformBatch<false, 3>(static_cast<char *>(dst->Ptr), m, static_cast<const char *>(src->Ptr),
                               count, dst->Stride, src->Stride);
}

// Both take exact values, such as the binary64 product of two binary32 ones.
static x87_cert_dd_t VxCertifiedSum(double first, double second) {
    const x87_cert_pair_t sum = x87_cert_two_sum(first, second);
    return x87_cert_dd_make(sum.hi, sum.lo, x87_cert_rounding(sum.hi, sum.lo, 0.0));
}
static x87_cert_dd_t VxCertifiedDifference(double first, double second) {
    return VxCertifiedSum(first, -second);
}

static inline float VxCertifiedStore(bool &certain, const x87_cert_dd_t &value) {
    if (VxCanStoreFloat(value.hi, fabs(value.lo) + value.err))
        return (float)value.hi;
    certain = false;
    return 0.0f;
}

static inline double VxFloatProduct(float first, float second) {
    return double(first) * second;
}

// Vx3DInverseMatrix at 64 bits and to nearest, in binary64 pairs with a bound on their distance from the x87's values.
// False when a stored value is not certain; the result is then as it was, as it is for a singular matrix.
static bool VxInverseCertified(VxMatrix &result, const VxMatrix &m) {
    bool certain = true;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 3; ++c)
            if (!x87_cert_input_safe_f32(m[r][c]))
                return false;

    const double firstPair = VxFloatProduct(m[1][1], m[2][2]), lastPair = VxFloatProduct(m[1][2], m[2][1]);
    const float firstSaved = VxCertifiedStore(certain, x87_cert_dd_exact(firstPair)),
                lastSaved = VxCertifiedStore(certain, x87_cert_dd_exact(lastPair));
    const x87_cert_dd_t terms[] = {
        x87_cert_dd_exact(VxCertifiedStore(certain, x87_cert_dd_mul_f64(firstPair, m[0][0]))),
        x87_cert_dd_mul_f64(VxFloatProduct(m[1][2], m[2][0]), m[0][1]),
        x87_cert_dd_mul_f64(VxFloatProduct(m[0][2], m[1][0]), m[2][1]),
        x87_cert_dd_neg(x87_cert_dd_mul_f64(VxFloatProduct(m[0][2], m[2][0]), m[1][1])),
        x87_cert_dd_neg(x87_cert_dd_mul_f64(VxFloatProduct(m[1][0], m[2][2]), m[0][1])),
        x87_cert_dd_neg(x87_cert_dd_mul_f64(lastPair, m[0][0]))};
    x87_cert_dd_t positive = x87_cert_dd_exact(0.0), negative = positive;
    for (int i = 0; i < 6; ++i) {
        const x87_cert_dd_t &term = terms[i];
        x87_cert_dd_t &sum = term.hi < 0.0 ? negative : positive;
        sum = x87_cert_dd_add(sum, term);
    }
    const x87_cert_dd_t determinant = x87_cert_dd_add(positive, negative);
    if (certain && determinant.hi == 0.0 && determinant.lo == 0.0 && determinant.err == 0.0)
        return true;
    const float savedDeterminant = VxCertifiedStore(certain, determinant);
    // The x87 calls a matrix singular below 1e-15; the ones near it are left to the extended arithmetic.
    if (!certain || !(fabs(savedDeterminant) > 1.0e-14 * (positive.hi - negative.hi)))
        return false;
    const x87_cert_dd_t reciprocal = x87_cert_dd_recip_f64(savedDeterminant);

    VxMatrix out;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            const int i = (c + 1) % 3, j = (c + 2) % 3;
            const int k = (r + 1) % 3, l = (r + 2) % 3;
            const double first = r + c ? VxFloatProduct(m[i][k], m[j][l]) : firstSaved;
            const double second = r + c ? VxFloatProduct(m[i][l], m[j][k]) : lastSaved;
            // The original negates the odd ones after the subtraction, which gives a zero its sign.
            out[r][c] =
                (r + c) & 1
                    ? VxCertifiedStore(
                          certain, x87_cert_dd_neg(x87_cert_dd_mul(VxCertifiedDifference(second, first), reciprocal)))
                    : VxCertifiedStore(certain, x87_cert_dd_mul(VxCertifiedDifference(first, second), reciprocal));
        }
    for (int c = 0; c < 3; ++c) {
        const double x = VxFloatProduct(m[3][0], out[0][c]);
        const double y = VxFloatProduct(m[3][1], out[1][c]);
        const double z = VxFloatProduct(m[3][2], out[2][c]);
        out[3][c] = VxCertifiedStore(certain, x87_cert_dd_neg(c == 2 ? x87_cert_dd_add_f64(VxCertifiedSum(z, y), x)
                                                                     : x87_cert_dd_add_f64(VxCertifiedSum(y, x), z)));
    }
    if (!certain)
        return false;
    out[0][3] = out[1][3] = out[2][3] = 0;
    out[3][3] = 1;
    result = out;
    return true;
}

void Vx3DInverseMatrix(VxMatrix &result, const VxMatrix &source) {
    const x87_ctx_t math = x87_ctx_from_cw(VxGetFPUControlWord());
    if (math.fast_64rn && VxUseHardwareRounding() && VxInverseCertified(result, source))
        return;
    const VxMatrix m = source;
    const x87_float80_t zero = x87_from_f32(0.0f);
    const x87_float80_t firstPair = VxExtendedProduct(math, m[1][1], m[2][2]);
    const x87_float80_t lastPair = VxExtendedProduct(math, m[1][2], m[2][1]);
    const float firstSaved = x87_to_f32(math, firstPair), lastSaved = x87_to_f32(math, lastPair);
    const x87_float80_t terms[] = {
        x87_round_f32(math, x87_mul(math, firstPair, x87_from_f32(m[0][0]))),
        x87_mul(math, VxExtendedProduct(math, m[1][2], m[2][0]), x87_from_f32(m[0][1])),
        x87_mul(math, VxExtendedProduct(math, m[0][2], m[1][0]), x87_from_f32(m[2][1])),
        x87_neg(x87_mul(math, VxExtendedProduct(math, m[0][2], m[2][0]), x87_from_f32(m[1][1]))),
        x87_neg(x87_mul(math, VxExtendedProduct(math, m[1][0], m[2][2]), x87_from_f32(m[0][1]))),
        x87_neg(x87_mul(math, lastPair, x87_from_f32(m[0][0])))};
    x87_float80_t positive = zero, negative = zero;
    for (int i = 0; i < 6; ++i) {
        if (x87_compare(terms[i], zero) < 0)
            negative = x87_add(math, negative, terms[i]);
        else
            positive = x87_add(math, positive, terms[i]);
    }
    const x87_float80_t determinant = x87_add(math, positive, negative);
    if (!x87_compare(determinant, zero))
        return;
    const float savedDeterminant = x87_to_f32(math, determinant);
    const x87_float80_t ratio =
        x87_div(math, x87_from_f32(savedDeterminant), x87_sub(math, positive, negative));
    const x87_float80_t absolute = x87_abs(ratio);
    if (x87_compare(absolute, x87_from_f64(1.0e-15)) < 0)
        return;
    const x87_float80_t reciprocal =
        x87_div(math, x87_from_f32(1.0f), x87_from_f32(savedDeterminant));
    VxMatrix out;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            const int i = (c + 1) % 3, j = (c + 2) % 3;
            const int k = (r + 1) % 3, l = (r + 2) % 3;
            x87_float80_t cofactor;
            if (r == 0 && c == 0) {
                cofactor = x87_sub(math, x87_from_f32(firstSaved), x87_from_f32(lastSaved));
            } else {
                const x87_float80_t first = VxExtendedProduct(math, m[i][k], m[j][l]);
                const x87_float80_t second = VxExtendedProduct(math, m[i][l], m[j][k]);
                // Preserve the original subtraction followed by negation,
                // including signed zero and directed rounding.
                cofactor = (r + c) & 1 ? x87_neg(x87_sub(math, second, first)) : x87_sub(math, first, second);
            }
            out[r][c] = x87_to_f32(math, x87_mul(math, cofactor, reciprocal));
        }
    for (int c = 0; c < 3; ++c) {
        const x87_float80_t x = VxExtendedProduct(math, m[3][0], out[0][c]);
        const x87_float80_t y = VxExtendedProduct(math, m[3][1], out[1][c]);
        const x87_float80_t z = VxExtendedProduct(math, m[3][2], out[2][c]);
        const x87_float80_t translation =
            c == 2 ? x87_add(math, x87_add(math, z, y), x) : x87_add(math, x87_add(math, y, x), z);
        out[3][c] = x87_to_f32(math, x87_neg(translation));
    }
    out[0][3] = out[1][3] = out[2][3] = 0;
    out[3][3] = 1;
    result = out;
}

// Only the float stores of FSIN and FCOS are needed. For |angle| <= 4096
// the quadrant fits in 12 bits, so its product with the leading 33 bits
// of pi/2 is exact. The difference from x87's 66-bit reduction is < 1e-17.
static bool VxSinCosCertified(float angle, float &s, float &c) {
    const uint32_t bits = VxFloatMagnitudeBits(angle);
    if (!bits) {
        s = angle;
        c = 1.0f;
        return true;
    }
    if (bits < 0x32000000u || bits > 0x45800000u) return false; // 2^-27 to 4096
    const int quadrant = (int)(angle * 0.63661977236758134 + (angle < 0 ? -0.5 : 0.5));
    const double x = (angle - quadrant * 1.57079632673412561417) - quadrant * 6.07710050650619225e-11;
    const double t = x * x;
    // On [-pi/4, pi/4] the first omitted terms are below 2.1e-14.
    // The sine error scales with x. Allow another 2e-17 for the split
    // reduction near multiples of pi/2, where a fixed 1e-12 loses precision.
    const double sp = 1.0 / 362880 + t * (-1.0 / 39916800 + t / 6227020800.0);
    const double cp = 1.0 / 40320 + t * (-1.0 / 3628800 + t * (1.0 / 479001600 - t / 87178291200.0));
    const double sine = x * (1.0 + t * (-1.0 / 6 + t * (1.0 / 120 + t * (-1.0 / 5040 + t * sp))));
    const double cosine = 1.0 + t * (-1.0 / 2 + t * (1.0 / 24 + t * (-1.0 / 720 + t * cp)));
    if (!VxRoundsToFloat(sine, 1e-13 * fabs(x) + 2e-17) ||
        !VxRoundsToFloat(cosine, 1e-13))
        return false;
    const float a = (float)sine, b = (float)cosine;
    const unsigned q = (unsigned)quadrant;
    s = (q & 1) ? b : a;
    c = (q & 1) ? a : b;
    if (q & 2) s = -s;
    if ((q + 1) & 2) c = -c;
    return true;
}

static void VxStoredSinCos(x87_ctx_t math, bool nearest, float angle, float &s, float &c) {
    if (nearest && VxSinCosCertified(angle, s, c))
        return;
    const x87_float80_t a = x87_from_f32(angle);
    c = x87_to_f32(math, x87_cos(math, a));
    s = x87_to_f32(math, x87_sin(math, a));
}

static inline bool VxIsSmallEulerAngle(float angle, const x87_float80_t &epsilon) {
    const x87_rel_t relation = x87_compare(x87_abs(x87_from_f32(angle)), epsilon);
    return relation == X87_LESS || relation == X87_EQUAL;
}

// 0x2429B280. The sines and cosines are stored to float, except the cosine of eaz, which stays in its register until
// its products are stored. An angle of at most 1e-8 (a double) counts as zero.
void Vx3DMatrixFromEulerAngles(VxMatrix &Mat, float eax, float eay, float eaz)
{
    float *const m = &Mat[0][0];
    const x87_ctx_t math = x87_ctx_from_cw(VxGetFPUControlWord());
    const x87_float80_t eps = x87_from_f64(9.99999993922529e-09);   // the qword at 0x242a0238
    const bool nearest = math.round == X87_ROUND_NEAREST && VxUseHardwareRounding();
    float sx, cx, sy, cy;
    VxStoredSinCos(math, nearest, eax, sx, cx);
    VxStoredSinCos(math, nearest, eay, sy, cy);
    x87_float80_t cz = x87_cos(math, x87_from_f32(eaz));
    float sz = x87_to_f32(math, x87_sin(math, x87_from_f32(eaz)));
    if (VxIsSmallEulerAngle(eax, eps)) { cx = 1.0f; sx = 0.0f; }
    if (VxIsSmallEulerAngle(eay, eps)) { cy = 1.0f; sy = 0.0f; }
    if (VxIsSmallEulerAngle(eaz, eps)) { cz = x87_from_f32(1.0f); sz = 0.0f; }
    const float t24 = x87_to_f32(math, x87_mul(math, x87_from_f32(cx), cz));
    const float t28 = x87_to_f32(math, x87_mul(math, x87_from_f32(sz), x87_from_f32(cx)));
    const float t14 = x87_to_f32(math, x87_mul(math, x87_from_f32(sx), cz));
    const float t20 = x87_to_f32(math, x87_mul(math, x87_from_f32(sz), x87_from_f32(sx)));
    m[0] = x87_to_f32(math, x87_mul(math, cz, x87_from_f32(cy)));
    m[4] = x87_to_f32(math, x87_sub(math, x87_mul(math, x87_from_f32(t14), x87_from_f32(sy)), x87_from_f32(t28)));
    m[8] = x87_to_f32(math, x87_add(math, x87_mul(math, x87_from_f32(t24), x87_from_f32(sy)), x87_from_f32(t20)));
    m[1] = x87_to_f32(math, x87_mul(math, x87_from_f32(sz), x87_from_f32(cy)));
    m[5] = x87_to_f32(math, x87_add(math, x87_mul(math, x87_from_f32(t20), x87_from_f32(sy)), x87_from_f32(t24)));
    m[9] = x87_to_f32(math, x87_sub(math, x87_mul(math, x87_from_f32(t28), x87_from_f32(sy)), x87_from_f32(t14)));
    m[2] = x87_to_f32(math, x87_neg(x87_from_f32(sy)));
    m[6] = x87_to_f32(math, x87_mul(math, x87_from_f32(sx), x87_from_f32(cy)));
    m[10] = x87_to_f32(math, x87_mul(math, x87_from_f32(cy), x87_from_f32(cx)));
    m[12] = m[13] = m[14] = 0.0f;
    m[3] = m[7] = m[11] = 0.0f;
    m[15] = 1.0f;
}

// RSQRTSS on a sum of squares. Subnormal inputs are treated as zero.
static float VxInverseLengthEstimate(float square) {
    uint32_t bits;
    memcpy(&bits, &square, sizeof(bits));
    const unsigned exponent = (bits >> 23) & 255;
    if (exponent == 0)
        bits = 0x7f800000u;
    else if (exponent == 255)
        bits = (bits & 0x7fffffu) ? bits | 0x00400000u : 0;
    else {
        // Reduce to [1,4). Use the midpoint of the top ten fraction bits,
        // in units of 1/2048, and round 8192 / sqrt(midpoint) to an integer.
        const unsigned fraction = (bits >> 13) & 1023;
        const unsigned midpoint = (2049 + 2 * fraction) << ((exponent + 1) & 1);
        unsigned significand = (unsigned)sqrt((8192.0 * 8192.0 * 2048.0) / midpoint);
        // Decide which side of the half step we are on with an exact integer
        // comparison, even when the host evaluates sqrt at 24-bit precision.
        const unsigned halfStep = 2 * significand + 1;
        if ((uint64_t)halfStep * halfStep * midpoint < ((uint64_t)1 << 39))
            ++significand;
        const unsigned resultExponent = (3 * 127 - 1 - exponent) / 2;
        bits = (resultExponent << 23) | ((significand - 4096) << 11);
    }
    float estimate;
    memcpy(&estimate, &bits, sizeof(estimate));
    return estimate;
}

// Bound the range of the squared length and the normalized components.
static inline bool VxRotationAxisInRange(const VxVector &axis) {
    const uint32_t x = VxFloatMagnitudeBits(axis.x);
    const uint32_t y = VxFloatMagnitudeBits(axis.y);
    const uint32_t z = VxFloatMagnitudeBits(axis.z);
    // Each nonzero component must be in [2^-12, 2^12].
    const uint32_t lower = 0x39800000u, upper = 0x45800000u;
    return (x | y | z) && (!x || x - lower <= upper - lower) &&
           (!y || y - lower <= upper - lower) && (!z || z - lower <= upper - lower);
}

// Binary32 products fit in binary64. Bound the three diagonal entries
// absolutely because the final addition can nearly cancel the product.
template <class T>
static bool VxRotationMatrix(VxMatrix &matrix, const VxVector &axis, float s, float c, x87_ctx_t math) {
    const T x = axis.x, y = axis.y, z = axis.z;
    const T xx = x * x, yy = y * y;
    const float zz = (float)(z * z), yz = (float)(z * y);
    const T t = T(1) - c;
    const float tf = (float)t;
    const T xs = s * x, zs = s * z;
    const float ys = (float)(s * y);
    const T xyt = t * (y * x), xzt = tf * (z * x), yzt = tf * T(yz);

    const T m00 = (T(1) - xx) * c + xx;
    const T m11 = (T(1) - yy) * c + yy;
    const T m22 = (T(1) - zz) * c + zz;
    const T m10 = zs + (float)xyt, m12 = yzt - xs, m21 = xs + yzt;
    if (math.fast_64rn) {
        const double relative = 4 * X87_CERT_U53_GUARD;
        const double diagonal = 8 * X87_CERT_U53_GUARD;
        if (!VxRoundsToFloat(xyt, relative * fabs(xyt)) ||
            !VxRoundsToFloat(xzt, relative * fabs(xzt)) ||
            !VxRoundsToFloat(m00, diagonal * (fabs(c) + xx)) ||
            !VxRoundsToFloat(m11, diagonal * (fabs(c) + yy)) ||
            !VxRoundsToFloat(m22, diagonal * (fabs(c) + zz)))
            return false;
        // With unit multipliers each sum is of two binary32 values. It
        // rounds to the same float at both precisions, including ties.
        if (!(fabsf(s) == 1.0f && tf == 1.0f) &&
            (!VxRoundsToFloat(m10, relative * fabs(m10)) ||
             !VxRoundsToFloat(m12, relative * fabs(m12)) ||
             !VxRoundsToFloat(m21, relative * fabs(m21))))
            return false;
    }
    matrix[0].Set((float)m00, (float)xyt - (float)zs, ys + (float)xzt, 0.0f);
    matrix[1].Set((float)m10, (float)m11, (float)m12, 0.0f);
    matrix[2].Set((float)xzt - ys, (float)m21, (float)m22, 0.0f);
    matrix[3].Set(0.0f, 0.0f, 0.0f, 1.0f);
    return true;
}

// The original SSE Normalize sums (zz + xx) + yy and stores three floats
// before the x87 matrix calculation. Preserve those stores on every host.
static VxVector VxRotationAxis(const VxVector &axis, bool useHardware) {
    if (useHardware) {
        const float square = (axis.z * axis.z + axis.x * axis.x) + axis.y * axis.y;
        const float inverse = VxInverseLengthEstimate(square);
        return VxVector(axis.x * inverse, axis.y * inverse, axis.z * inverse);
    }
    const float x2 = x87_multiply_float(axis.x, axis.x);
    const float y2 = x87_multiply_float(axis.y, axis.y);
    const float z2 = x87_multiply_float(axis.z, axis.z);
    const float inverse = VxInverseLengthEstimate(x87_add_float(x87_add_float(z2, x2), y2));
    return VxVector(x87_multiply_float(axis.x, inverse), x87_multiply_float(axis.y, inverse),
                    x87_multiply_float(axis.z, inverse));
}

static X87_CERT_COLD_NOINLINE void VxRotationMatrixExtended(VxMatrix &matrix, const VxVector &unit,
                                                           float s, float c, x87_ctx_t math) {
    // Preserve the original register spills, including the asymmetry between
    // the two uses of zs. Directed rounding also applies to sums of two floats.
    const x87_float80_t x = x87_from_f32(unit.x), y = x87_from_f32(unit.y), z = x87_from_f32(unit.z);
    const x87_float80_t xx = x87_mul(math, x, x), yy = x87_mul(math, y, y);
    const x87_float80_t zz = x87_round_f32(math, x87_mul(math, z, z));
    const x87_float80_t one = x87_from_f32(1.0f), cosAngle = x87_from_f32(c), sinAngle = x87_from_f32(s);
    const x87_float80_t t = x87_sub(math, one, cosAngle);
    const x87_float80_t tf = x87_round_f32(math, t);
    const x87_float80_t xs = x87_mul(math, sinAngle, x), zs = x87_mul(math, sinAngle, z);
    const x87_float80_t ys = x87_round_f32(math, x87_mul(math, sinAngle, y));
    const x87_float80_t xyt = x87_round_f32(math, x87_mul(math, t, x87_mul(math, y, x)));
    const x87_float80_t xzt = x87_round_f32(math, x87_mul(math, tf, x87_mul(math, z, x)));
    const x87_float80_t yzt = x87_mul(math, tf, x87_round_f32(math, x87_mul(math, z, y)));
    const x87_float80_t squares[] = {xx, yy, zz};
    for (int i = 0; i < 3; ++i) {
        const x87_float80_t product = x87_mul(math, x87_sub(math, one, squares[i]), cosAngle);
        matrix[i][i] = x87_to_f32(math, x87_add(math, product, squares[i]));
        matrix[i][3] = 0.0f;
    }
    matrix[0][1] = x87_to_f32(math, x87_sub(math, xyt, x87_round_f32(math, zs)));
    matrix[0][2] = x87_to_f32(math, x87_add(math, ys, xzt));
    matrix[1][0] = x87_to_f32(math, x87_add(math, zs, xyt));
    matrix[1][2] = x87_to_f32(math, x87_sub(math, yzt, xs));
    matrix[2][0] = x87_to_f32(math, x87_sub(math, xzt, ys));
    matrix[2][1] = x87_to_f32(math, x87_add(math, xs, yzt));
    matrix[3].Set(0.0f, 0.0f, 0.0f, 1.0f);
}

void Vx3DMatrixFromRotation(VxMatrix &matrix, const VxVector &axis, float angle) {
    const x87_ctx_t math = x87_ctx_from_cw(VxGetFPUControlWord());
    const bool hardware = VxUseHardwareRounding();
    const bool nearest = hardware && math.round == X87_ROUND_NEAREST;
    const bool normal = hardware && VxRotationAxisInRange(axis);
    const VxVector unit = VxRotationAxis(axis, normal);
    float s, c;
    VxStoredSinCos(math, nearest, angle, s, c);

    // For |c| >= 2^-27, 1-c is exact in binary64. This range also keeps
    // products and off-diagonal differences within the float exponent range.
    const uint32_t sine = VxFloatMagnitudeBits(s), cosine = VxFloatMagnitudeBits(c);
    if (nearest && normal && (!sine || sine >= 0x32000000u) &&
        (!cosine || (cosine >= 0x32000000u && cosine <= 0x3f800000u))) {
        if (math.prec == X87_PREC_24 ? VxRotationMatrix<float>(matrix, unit, s, c, math)
                                     : VxRotationMatrix<double>(matrix, unit, s, c, math))
            return;
    }
    VxRotationMatrixExtended(matrix, unit, s, c, math);
}
