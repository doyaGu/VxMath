#include "VxSIMD.h"

float VX_ESTIMATE_CONSUMER(float value) {
    return VxReciprocalSqrtEstimate(value);
}
