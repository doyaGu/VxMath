#include "VxMatrix.h"
#include "VxFPUControlWord.h"
#if VXMATH_ENABLE_X87_EMULATION
#include "VxFloat80.h"
#endif

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#if VXMATH_ENABLE_X87_EMULATION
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
#endif

static void BenchmarkVectors(unsigned count) {
    const VxVector axis(0.5f, -0.75f, 1.0f);
    VxVector input(1.0f, 0.75f, -0.5f), output;
    VxMatrix matrix = VxMatrix::Identity(), inverse;
    matrix[0].Set(0.98480773f, 0.17364816f, 0.0f);
    matrix[1].Set(-0.17364816f, 0.98480773f, 0.0f);
    volatile float checksum = 0.0f;
    clock_t begin = clock();
    for (unsigned i = 0; i < count; ++i) {
        input.x = (i & 1023) * (1.0f / 1024);
        output = Vx3DCrossProduct(input, axis);
        checksum = output.z;
    }
    printf("cross_ns=%.3f checksum=%.9g\n", (clock() - begin) * 1.0e9 / CLOCKS_PER_SEC / count, double(checksum));
    begin = clock();
    for (unsigned i = 0; i < count; ++i) {
        input.x = (i & 1023) * (1.0f / 1024);
        output = Vx3DNormalizeVector(input, 0.25f);
        checksum = output.y;
    }
    printf("normalize_ns=%.3f checksum=%.9g\n", (clock() - begin) * 1.0e9 / CLOCKS_PER_SEC / count, double(checksum));
    const unsigned matrices = count / 8 + 1;
    begin = clock();
    for (unsigned i = 0; i < matrices; ++i) {
        matrix[3].Set(float(i & 1023), -9.0f, 4.0f);
        Vx3DInverseMatrix(inverse, matrix);
        checksum = inverse[3][0];
    }
    printf("inverse_ns=%.3f checksum=%.9g\n", (clock() - begin) * 1.0e9 / CLOCKS_PER_SEC / matrices, double(checksum));
}

int main(int argc, char **argv) {
    const unsigned count = argc > 1 ? (unsigned)strtoul(argv[1], NULL, 10) : 3000000;
    if (!count || count > UINT_MAX / 16)
        return 2;
#if VXMATH_ENABLE_X87_EMULATION
    BenchmarkPrecision(count, VXFLOAT_PRECISION_24);
    BenchmarkPrecision(count, VXFLOAT_PRECISION_53);
    BenchmarkPrecision(count, VXFLOAT_PRECISION_64);
#endif

    VxSetFPUControlWord(0x037f);
    BenchmarkVectors(count);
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
           matrixSeconds > 0.0 ? pointCount / matrixSeconds / 1000000.0 : 0.0,
           double(checksum[0]), double(checksum[1]), double(checksum[2]));

    const clock_t rotateBegin = clock();
    for (unsigned i = 0; i < pointCount; ++i) {
        state = state * 1664525 + 1013904223;
        input.x = static_cast<float>(state & 1023) * (1.0f / 1024);
        Vx3DRotateVector(&output, matrix, &input);
        checksum[0] = output.x;
        checksum[1] = output.y;
        checksum[2] = output.z;
    }
    printf("rotate_ns=%.3f checksum=%.9g,%.9g,%.9g\n",
           (clock() - rotateBegin) * 1.0e9 / CLOCKS_PER_SEC / pointCount,
           double(checksum[0]), double(checksum[1]), double(checksum[2]));

    VxMatrix product, right = matrix;
    const clock_t productBegin = clock();
    for (unsigned i = 0; i < count; ++i) {
        right[3][0] = float(i & 1023);
        Vx3DMultiplyMatrix(product, matrix, right);
        checksum[0] = product[3][0];
        checksum[1] = product[3][1];
        checksum[2] = product[3][2];
    }
    printf("matrix_ns=%.3f checksum=%.9g,%.9g,%.9g\n",
           (clock() - productBegin) * 1.0e9 / CLOCKS_PER_SEC / count,
           double(checksum[0]), double(checksum[1]), double(checksum[2]));
    return 0;
}
