#ifndef VX_PARAMETER_MATH_H
#define VX_PARAMETER_MATH_H

#include "VxMathDefines.h"

#if VXMATH_ENABLE_X87_EMULATION
#include "VxFloat80.h"

#define VX_HAS_PARAMETER_MATH 1
namespace VxParameterMath {
VX_SCALAR_EXPORT float Add(float a, float b);
VX_SCALAR_EXPORT float Subtract(float a, float b);
VX_SCALAR_EXPORT float Multiply(float a, float b);
VX_SCALAR_EXPORT float Divide(float a, float b);
VX_SCALAR_EXPORT float Scale(float value, float factor);
VX_SCALAR_EXPORT float MixedDifference(double a, double b);
VX_SCALAR_EXPORT float MixedProduct(int32_t integer, float real);
VX_SCALAR_EXPORT float MixedQuotient(double a, double b);
VX_SCALAR_EXPORT float Negate(float value);
VX_SCALAR_EXPORT float Absolute(float value);
VX_SCALAR_EXPORT float Sqrt(float value);
VX_SCALAR_EXPORT float Asin(float value);
VX_SCALAR_EXPORT float Acos(float value);
VX_SCALAR_EXPORT float Sin(float value);
VX_SCALAR_EXPORT float Cos(float value);
VX_SCALAR_EXPORT float Tan(float value);
VX_SCALAR_EXPORT float Atan2(float y, float x);
} // namespace VxParameterMath
#endif

#endif
