#include "VxFloat80.h"
#include "VxMatrix.h"
#include "VxFPUControlWord.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <limits.h>

static void BenchmarkPrecision(unsigned count, VxFloatPrecision precision) {
    VxFloatContext context;
    VxFloatInitContext(context, precision, VXFLOAT_ROUND_NEAREST);
    const VxFloat80 a = VxFloat80Load(context, 0.753124f);
    const VxFloat80 b = VxFloat80Load(context, 0.00789f);
    VxFloat80 value = a;
    const clock_t begin = clock();
    for (unsigned i = 0; i < count; ++i)
        value = VxFloat80Add(context, b, VxFloat80Multiply(context, a, value));
    const double ns = (clock() - begin) * 1.0e9 / CLOCKS_PER_SEC;
    printf("precision=%u operations=%u ns_per_op=%.3f checksum=%04x:%016llx\n",
           (unsigned)precision, count * 2, ns / (2.0 * count),
           (unsigned)value.SignExponent, (unsigned long long)value.Significand);
}

int main(int argc, char **argv) {
    const unsigned count = argc > 1 ? (unsigned)strtoul(argv[1], NULL, 10) : 3000000;
    if (!count || count > UINT_MAX / 16)
        return 2;
    BenchmarkPrecision(count, VXFLOAT_PRECISION_24);
    BenchmarkPrecision(count, VXFLOAT_PRECISION_53);
    BenchmarkPrecision(count, VXFLOAT_PRECISION_64);

    VxSetFPUControlWord(0x037f);
    VxMatrix matrix = VxMatrix::Identity();
    matrix[0].Set(.9848077297f, .1736481637f, 0);
    matrix[1].Set(-.1736481637f, .9848077297f, 0);
    matrix[3].Set(17, -9, 4);
    VxVector input(.5f, .75f, 1), output;
    unsigned state = 0x12345678;
    volatile float checksum[3] = {};
    const unsigned pointCount = count * 16;
    const clock_t matrixBegin = clock();
    for (unsigned i = 0; i < pointCount; ++i) {
        state = state * 1664525 + 1013904223;
        input.x = static_cast<float>(state & 1023) * (1.0f / 1024);
        Vx3DMultiplyMatrixVector(&output, matrix, &input);
        checksum[0] = output.x;
        checksum[1] = output.y;
        checksum[2] = output.z;
    }
    const double matrixSeconds = static_cast<double>(clock() - matrixBegin) / CLOCKS_PER_SEC;
    printf("point_transforms=%u seconds=%.6f mop_per_second=%.3f checksum=%.9g,%.9g,%.9g\n", pointCount, matrixSeconds,
           pointCount / matrixSeconds / 1000000.0, static_cast<double>(checksum[0]), static_cast<double>(checksum[1]),
           static_cast<double>(checksum[2]));
    return 0;
}
