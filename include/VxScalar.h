#ifndef VXSCALAR_H
#define VXSCALAR_H

#include "VxMathDefines.h"

#if VXMATH_ENABLE_X87_EMULATION && !defined(VXMATH_SCALAR_STATIC)
#define VX_SCALAR_METHOD VX_EXPORT
#else
#define VX_SCALAR_METHOD
#endif

enum VxScalarRelation { VXSCALAR_LESS = -1, VXSCALAR_EQUAL, VXSCALAR_GREATER, VXSCALAR_UNORDERED };

class VxScalar;

// Capture precision and rounding once per sequence. Loads do not round.
class VxScalarContext {
public:
    VX_SCALAR_METHOD VxScalarContext();
    VX_SCALAR_METHOD VxScalar Load(float value) const;
    VX_SCALAR_METHOD VxScalar Load(double value) const;
    VX_SCALAR_METHOD VxScalar Load(int32_t value) const;

    // Require an explicit choice for other representations in both modes.
    template <class T> VxScalar Load(T) const = delete;

#if VXMATH_ENABLE_X87_EMULATION
private:
    friend class VxScalar;
    uint8_t m_Precision;
    uint8_t m_Rounding;
#endif
};

// Values keep their mode independently of the lifetime of the context.
// Only ToFloat and ToDouble round to the corresponding storage format.
#if VXMATH_ENABLE_X87_EMULATION
class alignas(8) VxScalar {
#else
class alignas(double) VxScalar {
#endif
public:
    VX_SCALAR_METHOD float ToFloat() const;
    VX_SCALAR_METHOD double ToDouble() const;
    VX_SCALAR_METHOD VxScalar SquareRoot() const;
    VX_SCALAR_METHOD VxScalarRelation Compare(const VxScalar &other) const;
    VxScalar Absolute() const;
    VxScalar operator-() const;

    VX_SCALAR_METHOD VxScalar operator+(const VxScalar &other) const;
    VX_SCALAR_METHOD VxScalar operator-(const VxScalar &other) const;
    VX_SCALAR_METHOD VxScalar operator*(const VxScalar &other) const;
    VX_SCALAR_METHOD VxScalar operator/(const VxScalar &other) const;

    template <class T> VxScalar &operator+=(const T &other);
    template <class T> VxScalar &operator-=(const T &other);
    template <class T> VxScalar &operator*=(const T &other);
    template <class T> VxScalar &operator/=(const T &other);

    bool operator==(const VxScalar &other) const;
    bool operator!=(const VxScalar &other) const;
    bool operator<(const VxScalar &other) const;
    bool operator>(const VxScalar &other) const;
    bool operator<=(const VxScalar &other) const;
    bool operator>=(const VxScalar &other) const;

    // Use the scalar's mode for the other operand, in the original order.
    template <class T> VxScalar operator+(T b) const;
    template <class T> VxScalar operator-(T b) const;
    template <class T> VxScalar operator*(T b) const;
    template <class T> VxScalar operator/(T b) const;
    template <class T> bool operator==(T b) const;
    template <class T> bool operator!=(T b) const;
    template <class T> bool operator<(T b) const;
    template <class T> bool operator>(T b) const;
    template <class T> bool operator<=(T b) const;
    template <class T> bool operator>=(T b) const;

    template <class T> friend VxScalar operator+(T a, const VxScalar &b);
    template <class T> friend VxScalar operator-(T a, const VxScalar &b);
    template <class T> friend VxScalar operator*(T a, const VxScalar &b);
    template <class T> friend VxScalar operator/(T a, const VxScalar &b);
    template <class T> friend bool operator==(T a, const VxScalar &b);
    template <class T> friend bool operator!=(T a, const VxScalar &b);
    template <class T> friend bool operator<(T a, const VxScalar &b);
    template <class T> friend bool operator>(T a, const VxScalar &b);
    template <class T> friend bool operator<=(T a, const VxScalar &b);
    template <class T> friend bool operator>=(T a, const VxScalar &b);

private:
    friend class VxScalarContext;

#if VXMATH_ENABLE_X87_EMULATION
    uint64_t m_Significand;
    uint16_t m_SignExponent;
    VxScalarContext m_Context;

    VxScalar(const VxScalarContext &context, uint16_t signExponent, uint64_t significand);
    const VxScalarContext &Context() const { return m_Context; }
    void CheckMode(const VxScalar &other) const;
#else
    double m_Value;

    explicit VxScalar(double value) : m_Value(value) {}
    VxScalarContext Context() const { return VxScalarContext(); }
#endif
};

#undef VX_SCALAR_METHOD

#include "VxScalar.inl"

#endif // VXSCALAR_H
