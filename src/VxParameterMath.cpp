#include "VxParameterMath.h"
#include "VxFloat80.h"

#include <libx87/cert.h>
#include <libx87/x87.h>

#include <cfloat>
#include <cmath>
#include <cstring>

// CK2's scalar parameter bindings use single significand precision before
// storing each result to FLOAT. Use the VxMath numerical backend for both steps.
struct Arithmetic {
    VxFloatContext context;
    Arithmetic() { VxFloatInitContext(context, VXFLOAT_PRECISION_24); }
    template<class T> VxFloat80 load(T value) { return VxFloat80Load(context, value); }
    float store(const VxFloat80 &value) { return VxFloat80StoreFloat(context, value); }
};

static uint32_t bits(float value) {
    uint32_t word;
    std::memcpy(&word, &value, sizeof(word));
    return word;
}

static float fromBits(uint32_t word) {
    float value;
    std::memcpy(&value, &word, sizeof(value));
    return value;
}

// A binary32 memory operand retains its signaling bit until the arithmetic
// instruction. A register operand has already been quieted by its load.
static float arithmeticResult(float result, float reg, float mem) {
    if (!std::isnan(result)) return result;
    const uint32_t r = bits(reg) | 0x00400000u;
    const uint32_t m = bits(mem);
    if (std::isnan(reg)) {
        const uint32_t rm = r & 0x7fffffffu, mm = m & 0x7fffffffu;
        return fromBits(mm > rm || (mm == rm && m < r) ? m : r);
    }
    return fromBits(std::isnan(mem) ? m | 0x00400000u : 0xffc00000u);
}

// A sum of two floats is a multiple of 2^-149. Even a subnormal
// difference is exact, so the final store cannot round a second time.
static bool CanAddFloats(float a, float b) {
#if X87_CERT_SSE2 || X87_CERT_NEON || defined(__wasm__) || (defined(__arm__) && defined(__ARM_FP))
    // Let software handle infinities and signaling NaNs before any host operation.
    return FLT_EVAL_METHOD == 0 && (bits(a) & 0x7fffffffu) < 0x7f800000u &&
           (bits(b) & 0x7fffffffu) < 0x7f800000u && x87_cert_round_nearest();
#else
    return false;
#endif
}

namespace VxParameterMath {
float Add(float a, float b) {
    if (CanAddFloats(a, b)) return a + b;
    return arithmeticResult(x87_add_float(a, b), b, a);
}

float Subtract(float a, float b) {
    if (CanAddFloats(a, b)) return a - b;
    return arithmeticResult(x87_add_float(a, -b), a, b);
}

float Multiply(float a, float b) {
    Arithmetic fp;
    return arithmeticResult(fp.store(VxFloat80Multiply(fp.context, fp.load(a), fp.load(b))), b, a);
}

float Divide(float a, float b) {
    Arithmetic fp;
    return arithmeticResult(fp.store(VxFloat80Divide(fp.context, fp.load(a), fp.load(b))), a, b);
}

float Scale(float a, float b) {
    Arithmetic fp;
    return arithmeticResult(fp.store(VxFloat80Multiply(fp.context, fp.load(a), fp.load(b))), a, b);
}

float MixedDifference(double a, double b) {
    Arithmetic fp;
    return fp.store(VxFloat80Subtract(fp.context, fp.load(a), fp.load(b)));
}

float MixedProduct(int32_t a, float b) {
    Arithmetic fp;
    return fp.store(VxFloat80Multiply(fp.context, fp.load(a), fp.load(b)));
}

float MixedQuotient(double a, double b) {
    Arithmetic fp;
    return fp.store(VxFloat80Divide(fp.context, fp.load(a), fp.load(b)));
}

float Atan2(float a, float b) {
    Arithmetic fp;
    return fp.store(VxFloat80Arctangent(fp.context, fp.load(a), fp.load(b)));
}

float Sqrt(float value) {
    Arithmetic fp;
    return fp.store(VxFloat80SquareRoot(fp.context, fp.load(value)));
}

float Absolute(float value) {
    Arithmetic fp;
    return fp.store(VxFloat80Absolute(fp.context, fp.load(value)));
}

float Negate(float value) {
    Arithmetic fp;
    return fp.store(VxFloat80Negate(fp.context, fp.load(value)));
}

float Sin(float value) {
    Arithmetic fp;
    return fp.store(VxFloat80Sine(fp.context, fp.load(value)));
}

float Cos(float value) {
    Arithmetic fp;
    return fp.store(VxFloat80Cosine(fp.context, fp.load(value)));
}

float Tan(float value) {
    Arithmetic fp;
    bool outOfRange = false;
    const VxFloat80 result = VxFloat80Tangent(fp.context, fp.load(value), &outOfRange);
    // On range failure the stock callback pops the missing second stack entry.
    return outOfRange ? fromBits(0xffc00000u) : fp.store(result);
}

float Asin(float value) {
    return std::fabs(value) > 1.0f ? fromBits(0xffc00000u) : static_cast<float>(std::asin(static_cast<double>(value)));
}

float Acos(float value) {
    if (std::isnan(value)) return fromBits(bits(value) | 0x00400000u);
    if (std::fabs(value) > 1.0f) return fromBits(0xffc00000u);
    return static_cast<float>(std::acos(static_cast<double>(value)));
}
} // namespace VxParameterMath
