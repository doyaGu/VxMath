#include "VxScalar.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Build the native scalar implementation without the rest of VxMath or libx87.
int main()
{
    const VxScalarContext math;
    const VxScalar one = math.Load(1);
    const VxScalar nine = math.Load(9.0f);
    const VxScalar root = nine.SquareRoot();
    unsigned failures = root.ToFloat() != 3.0f;
    failures += (math.Load(16777217) + 0.25).ToDouble() != 16777217.25;
    failures += (3.0f / root).ToFloat() != 1.0f;
    failures += (nine / root).ToDouble() != 3.0;
    const VxScalar precise = math.Load(16777217.0);
    failures += precise.ToDouble() != 16777217.0;
    failures += precise.ToFloat() != 16777216.0f;
    failures += one.Compare(root) != VXSCALAR_LESS;
    const float negative_zero = (-math.Load(0)).ToFloat();
    uint32_t bits;
    memcpy(&bits, &negative_zero, sizeof(bits));
    failures += bits != 0x80000000u;
    printf("native scalar isolation failures: %u\n", failures);
    return failures ? 1 : 0;
}
