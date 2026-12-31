#include <gtest/gtest.h>

#include "VxBbox.h"
#include "VxFPUControlWord.h"
#include "VxScalar.h"
#include "VxVector.h"

#include <string.h>

VxVector VxTestLibraryNormalize(const VxVector &value);
float VxTestLibraryMagnitude(const VxVector &value);

TEST(ScalarConsumerTest, Ia32CallerUsesLibraryVectorEvaluation) {
    struct RestoreControl {
        XWORD Word = VxGetFPUControlWord();
        ~RestoreControl() { VxSetFPUControlWord(Word); }
    } restore;
    VxVector (*volatile referenceNormalize)(const VxVector &) = VxTestLibraryNormalize;
    float (*volatile referenceMagnitude)(const VxVector &) = VxTestLibraryMagnitude;
    const VxVector inputs[] = {VxVector(.9848077297f, .1736481637f, 0), VxVector(-.963630438f, 0, .267238319f),
                               VxVector(.968147635f, 0, .250380158f)};
    const XWORD precisions[] = {0, 0x0200, 0x0300};
    for (XWORD precision : precisions) {
        VxSetFPUControlWord(static_cast<XWORD>((restore.Word & ~0x0f00) | precision | 0x003f));
        for (const VxVector &input : inputs) {
            const VxVector expected = referenceNormalize(input);
            const VxVector actual = Normalize(input);
            for (int component = 0; component < 3; ++component)
                EXPECT_EQ(expected[component], actual[component]);
            EXPECT_EQ(referenceMagnitude(input), Magnitude(input));
        }
    }
}

TEST(ScalarConsumerTest, Ia32CallerUsesLibraryScalarAndMatrixPrecision) {
    const XWORD saved = VxGetFPUControlWord();
    VxSetFPUControlWord(static_cast<XWORD>((saved & ~0x0f00) | 0x003f));
    // A 24-bit caller loses the unit on the first add. The native library
    // accumulates in double except for the pairwise float matrix product.
    volatile float large = 16777216.0f;
    const VxScalarContext math;
    const double scalar = (math.Load(large) + 1 - large).ToDouble();
    const double difference = (math.Load(large) - 0.5 - large).ToDouble();
    volatile int factor = 4097;
    const double productError = (math.Load(factor) * factor - 16785408).ToDouble();
    const double quotient = (math.Load(1) / 3).ToDouble();
    const double root = math.Load(2).SquareRoot().ToDouble();
    VxMatrix m = VxMatrix::Identity();
    m[0][0] = large;
    m[1][0] = 1;
    m[2][0] = -large;
    const VxVector input(1, 1, 1);
    VxVector point, batch, corners[8];
    Vx3DMultiplyMatrixVector(&point, m, &input);
    Vx3DMultiplyMatrixVectorMany(&batch, m, &input, 1, sizeof(input));
    VxBbox(input, input).TransformTo(corners, m);
    VxMatrix b = VxMatrix::Identity(), product;
    b[0].Set(1, 1, 1, 0);
    Vx3DMultiplyMatrix4(product, m, b);
    VxSetFPUControlWord(saved);
    EXPECT_EQ(1.0, scalar);
    EXPECT_EQ(-0.5, difference);
    EXPECT_EQ(1.0, productError);
    EXPECT_EQ(0.33333333333333331, quotient);
    EXPECT_EQ(1.4142135623730951, root);
    EXPECT_EQ(1.0f, point.x);
    EXPECT_EQ(1.0f, batch.x);
    EXPECT_EQ(1.0f, corners[0].x);
    EXPECT_EQ(0.0f, product[0][0]);
}

TEST(ScalarConsumerTest, Ia32BoxTransformRoundsEveryStep) {
    struct RestoreControl {
        XWORD Word = VxGetFPUControlWord();
        ~RestoreControl() { VxSetFPUControlWord(Word); }
    } restore;
    const VxBbox box(VxVector(-1.1f, -0.3f, 2.7f), VxVector(1.3f, 0.9f, 3.1f));
    VxMatrix matrix = VxMatrix::Identity();
    matrix[0].Set(0.6f, 0, -0.8f, 0);
    matrix[2].Set(0.8f, 0, 0.6f, 0);
    matrix[3].Set(10.1f, 20.2f, 30.3f, 1);
    // Max then Min; the expected bits are the original VxMath.dll's.
    const uint32_t expected[6] = {0x4155c291, 0x41a8cccd, 0x420428f6, 0x4139999b, 0x419f3333, 0x41f70a3d};
    const XWORD precisions[] = {0, 0x0200, 0x0300};
    for (XWORD precision : precisions) {
        VxSetFPUControlWord(static_cast<XWORD>((restore.Word & ~0x0f00) | precision | 0x003f));
        VxBbox actual;
        actual.TransformFrom(box, matrix);
        EXPECT_EQ(0, memcmp(&actual, expected, sizeof(expected))) << precision;
    }
}
