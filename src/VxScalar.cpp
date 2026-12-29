#include "VxScalar.h"
#include "VxFPUControlWord.h"

#include <libx87/x87.h>
#include <assert.h>

VxScalarContext::VxScalarContext() {
    const x87_ctx_t control = x87_ctx_from_cw(VxGetFPUControlWord());
    m_Precision = control.prec;
    m_Rounding = control.round;
}

VxScalar::VxScalar(const VxScalarContext &context, uint16_t signExponent, uint64_t significand)
    : m_Significand(significand), m_SignExponent(signExponent), m_Context(context) {}

VxScalar VxScalarContext::Load(float value) const {
    const x87_float80_t input = x87_from_f32(value);
    return VxScalar(*this, input.se, input.sig);
}

VxScalar VxScalarContext::Load(double value) const {
    const x87_float80_t input = x87_from_f64(value);
    return VxScalar(*this, input.se, input.sig);
}

VxScalar VxScalarContext::Load(int32_t value) const {
    const x87_float80_t input = x87_from_i32(value);
    return VxScalar(*this, input.se, input.sig);
}

void VxScalar::CheckMode(const VxScalar &other) const {
    assert(m_Context.m_Precision == other.m_Context.m_Precision && m_Context.m_Rounding == other.m_Context.m_Rounding);
    (void)other;
}

static inline x87_ctx_t VxScalarControl(uint8_t precision, uint8_t rounding) {
    return x87_ctx_make(static_cast<x87_prec_t>(precision), static_cast<x87_round_t>(rounding));
}

float VxScalar::ToFloat() const {
    const x87_ctx_t control = VxScalarControl(m_Context.m_Precision, m_Context.m_Rounding);
    return x87_to_f32(control, x87_from_bits(m_SignExponent, m_Significand));
}

double VxScalar::ToDouble() const {
    const x87_ctx_t control = VxScalarControl(m_Context.m_Precision, m_Context.m_Rounding);
    return x87_to_f64(control, x87_from_bits(m_SignExponent, m_Significand));
}

VxScalarRelation VxScalar::Compare(const VxScalar &other) const {
    CheckMode(other);
    const x87_float80_t a = x87_from_bits(m_SignExponent, m_Significand);
    const x87_float80_t b = x87_from_bits(other.m_SignExponent, other.m_Significand);
    return static_cast<VxScalarRelation>(x87_compare(a, b));
}

VxScalar VxScalar::SquareRoot() const {
    const x87_ctx_t control = VxScalarControl(m_Context.m_Precision, m_Context.m_Rounding);
    const x87_float80_t result = x87_sqrt(control, x87_from_bits(m_SignExponent, m_Significand));
    return VxScalar(m_Context, result.se, result.sig);
}

VxScalar VxScalar::operator+(const VxScalar &other) const {
    CheckMode(other);
    const x87_ctx_t control = VxScalarControl(m_Context.m_Precision, m_Context.m_Rounding);
    const x87_float80_t a = x87_from_bits(m_SignExponent, m_Significand);
    const x87_float80_t b = x87_from_bits(other.m_SignExponent, other.m_Significand);
    const x87_float80_t result = x87_add(control, a, b);
    return VxScalar(m_Context, result.se, result.sig);
}

VxScalar VxScalar::operator-(const VxScalar &other) const {
    CheckMode(other);
    const x87_ctx_t control = VxScalarControl(m_Context.m_Precision, m_Context.m_Rounding);
    const x87_float80_t a = x87_from_bits(m_SignExponent, m_Significand);
    const x87_float80_t b = x87_from_bits(other.m_SignExponent, other.m_Significand);
    const x87_float80_t result = x87_sub(control, a, b);
    return VxScalar(m_Context, result.se, result.sig);
}

VxScalar VxScalar::operator*(const VxScalar &other) const {
    CheckMode(other);
    const x87_ctx_t control = VxScalarControl(m_Context.m_Precision, m_Context.m_Rounding);
    const x87_float80_t a = x87_from_bits(m_SignExponent, m_Significand);
    const x87_float80_t b = x87_from_bits(other.m_SignExponent, other.m_Significand);
    const x87_float80_t result = x87_mul(control, a, b);
    return VxScalar(m_Context, result.se, result.sig);
}

VxScalar VxScalar::operator/(const VxScalar &other) const {
    CheckMode(other);
    const x87_ctx_t control = VxScalarControl(m_Context.m_Precision, m_Context.m_Rounding);
    const x87_float80_t a = x87_from_bits(m_SignExponent, m_Significand);
    const x87_float80_t b = x87_from_bits(other.m_SignExponent, other.m_Significand);
    const x87_float80_t result = x87_div(control, a, b);
    return VxScalar(m_Context, result.se, result.sig);
}
