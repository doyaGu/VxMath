#ifndef VXFLOAT80MATH_H
#define VXFLOAT80MATH_H

#include "VxBbox.h"
#include "VxMatrix.h"
#include "VxSIMD.h"

#include <libx87/cert.h>
#include <float.h>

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

// At or above 2^-39 every float is a multiple of 2^-62. Products and
// every partial sum are multiples of 2^-124, including after cancellation.
// Consequently neither input nor result flushing can change these operations.
static const uint32_t VxProductMinimum = 0x2c000000u;

#if defined(VX_SIMD_SSE)
static VX_SIMD_INLINE __m128 VxTransformXYZ(__m128 a, __m128 b, __m128 c, const VxVector *in) {
    const __m128 x = _mm_mul_ps(a, _mm_set1_ps(in->x));
    const __m128 y = _mm_mul_ps(b, _mm_set1_ps(in->y));
    const __m128 z = _mm_mul_ps(c, _mm_set1_ps(in->z));
    return _mm_add_ps(_mm_add_ps(x, y), z);
}

static VX_SIMD_INLINE void VxBoxCorners24(VxVector *p, __m128 base, __m128 size, __m128 a, __m128 b, __m128 c) {
    const __m128 x = _mm_mul_ps(a, _mm_shuffle_ps(size, size, 0));
    const __m128 y = _mm_mul_ps(b, _mm_shuffle_ps(size, size, 0x55));
    const __m128 z = _mm_mul_ps(c, _mm_shuffle_ps(size, size, 0xaa));
    VxBoxFace(p, base, y, z);
    VxBoxFace(p + 4, _mm_add_ps(base, x), y, z);
}
#endif

#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

void VxTransformBox(VxVector *p, const VxBbox &box, const VxMatrix &m, XWORD word, VxProductMode mode);

#if defined(VX_MATH_AVX2) && defined(VX_SIMD_X64) && defined(VX_SIMD_SSE2) && !defined(VX_SIMD_USE_SIMDE)
#define VX_MATH_USE_AVX2 1
void VxMatrixProduct4Float32(VxMatrix &result, const VxMatrix &a, const VxMatrix &b);
// Do not inline AVX2 instructions into a baseline caller during LTO.
#if defined(_MSC_VER)
#define VX_AVX2_ENTRY __declspec(noinline)
#elif defined(__GNUC__)
#define VX_AVX2_ENTRY __attribute__((noinline))
#else
#define VX_AVX2_ENTRY
#endif
VX_AVX2_ENTRY void VxMatrixProduct4AVX2(VxMatrix &result, const VxMatrix &a, const VxMatrix &b);
VX_AVX2_ENTRY void VxBoxCornersAVX2(const VxBbox &box, VxVector *p, const VxMatrix &m);
#undef VX_AVX2_ENTRY
#endif

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#endif // VXFLOAT80MATH_H
