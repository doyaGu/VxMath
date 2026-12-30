#ifndef VXFLOATROUNDING_H
#define VXFLOATROUNDING_H

#include <libx87/cert.h>
#include <math.h>

// The caller has checked round-to-nearest for the whole calculation.
// The error includes the rounding of both interval endpoints.
static inline bool VxRoundsToFloat(double value, double error) {
    return (float)(value - error) == (float)(value + error);
}

// Exclude underflow and preserve the sign of exact zero. The extra
// allowance covers rounding the two endpoints in double precision.
static inline bool VxCanStoreFloat(double value, double error) {
    const double magnitude = fabs(value);
    if (magnitude == 0.0)
        return error == 0.0;
    return magnitude >= X87_CERT_F32_MIN && magnitude <= X87_CERT_F32_MAX &&
           (error == 0.0 || VxRoundsToFloat(value, error + 2 * X87_CERT_U53_GUARD * magnitude));
}

#endif // VXFLOATROUNDING_H
