#ifndef VXSCALAR_INL
#define VXSCALAR_INL

#if VXMATH_ENABLE_X87_EMULATION

inline VxScalar VxScalar::Absolute() const {
    VxScalar result = *this;
    result.m_SignExponent &= 0x7fff;
    return result;
}

inline VxScalar VxScalar::operator-() const {
    VxScalar result = *this;
    result.m_SignExponent ^= 0x8000;
    return result;
}

inline bool VxScalar::operator==(const VxScalar &other) const { return Compare(other) == VXSCALAR_EQUAL; }
inline bool VxScalar::operator!=(const VxScalar &other) const { return Compare(other) != VXSCALAR_EQUAL; }
inline bool VxScalar::operator<(const VxScalar &other) const { return Compare(other) == VXSCALAR_LESS; }
inline bool VxScalar::operator>(const VxScalar &other) const { return Compare(other) == VXSCALAR_GREATER; }

inline bool VxScalar::operator<=(const VxScalar &other) const {
    const VxScalarRelation relation = Compare(other);
    return relation == VXSCALAR_LESS || relation == VXSCALAR_EQUAL;
}

inline bool VxScalar::operator>=(const VxScalar &other) const {
    const VxScalarRelation relation = Compare(other);
    return relation == VXSCALAR_GREATER || relation == VXSCALAR_EQUAL;
}

#else
#include <math.h>

inline VxScalarContext::VxScalarContext() {}
inline VxScalar VxScalarContext::Load(float value) const { return VxScalar(value); }
inline VxScalar VxScalarContext::Load(double value) const { return VxScalar(value); }
inline VxScalar VxScalarContext::Load(int32_t value) const { return VxScalar(value); }

inline float VxScalar::ToFloat() const {
    volatile float stored = static_cast<float>(m_Value);
    return stored;
}

inline double VxScalar::ToDouble() const {
    volatile double stored = m_Value;
    return stored;
}

inline VxScalar VxScalar::SquareRoot() const { return VxScalar(sqrt(m_Value)); }
inline VxScalar VxScalar::Absolute() const { return VxScalar(fabs(m_Value)); }
inline VxScalar VxScalar::operator-() const { return VxScalar(-m_Value); }
inline VxScalar VxScalar::operator+(const VxScalar &other) const { return VxScalar(m_Value + other.m_Value); }
inline VxScalar VxScalar::operator-(const VxScalar &other) const { return VxScalar(m_Value - other.m_Value); }
inline VxScalar VxScalar::operator*(const VxScalar &other) const { return VxScalar(m_Value * other.m_Value); }
inline VxScalar VxScalar::operator/(const VxScalar &other) const { return VxScalar(m_Value / other.m_Value); }

inline VxScalarRelation VxScalar::Compare(const VxScalar &other) const {
    if (m_Value < other.m_Value)
        return VXSCALAR_LESS;
    if (m_Value > other.m_Value)
        return VXSCALAR_GREATER;
    return m_Value == other.m_Value ? VXSCALAR_EQUAL : VXSCALAR_UNORDERED;
}

inline bool VxScalar::operator==(const VxScalar &other) const { return m_Value == other.m_Value; }
inline bool VxScalar::operator!=(const VxScalar &other) const { return m_Value != other.m_Value; }
inline bool VxScalar::operator<(const VxScalar &other) const { return m_Value < other.m_Value; }
inline bool VxScalar::operator>(const VxScalar &other) const { return m_Value > other.m_Value; }
inline bool VxScalar::operator<=(const VxScalar &other) const { return m_Value <= other.m_Value; }
inline bool VxScalar::operator>=(const VxScalar &other) const { return m_Value >= other.m_Value; }

#endif

template <class T> inline VxScalar &VxScalar::operator+=(const T &other) { return *this = *this + other; }
template <class T> inline VxScalar &VxScalar::operator-=(const T &other) { return *this = *this - other; }
template <class T> inline VxScalar &VxScalar::operator*=(const T &other) { return *this = *this * other; }
template <class T> inline VxScalar &VxScalar::operator/=(const T &other) { return *this = *this / other; }

template <class T> inline VxScalar VxScalar::operator+(T b) const { return *this + Context().Load(b); }
template <class T> inline VxScalar VxScalar::operator-(T b) const { return *this - Context().Load(b); }
template <class T> inline VxScalar VxScalar::operator*(T b) const { return *this * Context().Load(b); }
template <class T> inline VxScalar VxScalar::operator/(T b) const { return *this / Context().Load(b); }
template <class T> inline bool VxScalar::operator==(T b) const { return *this == Context().Load(b); }
template <class T> inline bool VxScalar::operator!=(T b) const { return *this != Context().Load(b); }
template <class T> inline bool VxScalar::operator<(T b) const { return *this < Context().Load(b); }
template <class T> inline bool VxScalar::operator>(T b) const { return *this > Context().Load(b); }
template <class T> inline bool VxScalar::operator<=(T b) const { return *this <= Context().Load(b); }
template <class T> inline bool VxScalar::operator>=(T b) const { return *this >= Context().Load(b); }

template <class T> inline VxScalar operator+(T a, const VxScalar &b) { return b.Context().Load(a) + b; }
template <class T> inline VxScalar operator-(T a, const VxScalar &b) { return b.Context().Load(a) - b; }
template <class T> inline VxScalar operator*(T a, const VxScalar &b) { return b.Context().Load(a) * b; }
template <class T> inline VxScalar operator/(T a, const VxScalar &b) { return b.Context().Load(a) / b; }
template <class T> inline bool operator==(T a, const VxScalar &b) { return b.Context().Load(a) == b; }
template <class T> inline bool operator!=(T a, const VxScalar &b) { return b.Context().Load(a) != b; }
template <class T> inline bool operator<(T a, const VxScalar &b) { return b.Context().Load(a) < b; }
template <class T> inline bool operator>(T a, const VxScalar &b) { return b.Context().Load(a) > b; }
template <class T> inline bool operator<=(T a, const VxScalar &b) { return b.Context().Load(a) <= b; }
template <class T> inline bool operator>=(T a, const VxScalar &b) { return b.Context().Load(a) >= b; }

#endif // VXSCALAR_INL
