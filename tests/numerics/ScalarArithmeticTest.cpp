#include <gtest/gtest.h>

#include "VxFPUControlWord.h"
#include "VxScalar.h"
#include "VxBbox.h"
#include "VxMatrix.h"
#if VXMATH_ENABLE_X87_EMULATION
#include "VxFloat80.h"
#endif

#include <string.h>

class ScalarArithmeticTest : public ::testing::Test {
  protected:
    XWORD SavedWord = 0;

    void SetUp() override {
        SavedWord = VxGetFPUControlWord();
        VxSetFPUControlWord(static_cast<XWORD>((SavedWord & ~0x0f00) | 0x0300 | 0x003f));
    }

    void TearDown() override { VxSetFPUControlWord(SavedWord); }
};

static void CheckVectorBits(const VxVector &v, uint32_t x, uint32_t y, uint32_t z) {
    uint32_t bits[3];
    memcpy(bits, &v.x, sizeof(bits));
    EXPECT_EQ(x, bits[0]);
    EXPECT_EQ(y, bits[1]);
    EXPECT_EQ(z, bits[2]);
}

TEST_F(ScalarArithmeticTest, VectorOperatorsPreserveTheFirstNaNAndQuietSignalingOperands) {
    const uint32_t bits[] = {0x7fc01234u, 0xff801234u, 0xffc05678u};
    float f[3];
    memcpy(f, bits, sizeof(f));
    const VxVector a(f[0], f[1], 1), b(f[1], f[2], f[2]);
    const uint32_t quiet = 0xffc01234u;
    CheckVectorBits(a + b, bits[0], quiet, bits[2]);
    CheckVectorBits(a - b, bits[0], quiet, bits[2]);
    CheckVectorBits(a * b, bits[0], quiet, bits[2]);
    CheckVectorBits(a / b, bits[0], quiet, bits[2]);
    CheckVectorBits(a * f[2], bits[0], quiet, bits[2]);
    CheckVectorBits(f[2] * a, bits[0], quiet, bits[2]);
    CheckVectorBits(a / f[2], bits[0], quiet, bits[2]);
    VxVector v = a;
    CheckVectorBits(v += b, bits[0], quiet, bits[2]);
    CheckVectorBits(v -= b, bits[0], quiet, bits[2]);
    CheckVectorBits(v *= b, bits[0], quiet, bits[2]);
    CheckVectorBits(v /= b, bits[0], quiet, bits[2]);
    CheckVectorBits(VxVector(0, -0.0f, 1) / VxVector(0, 1, -0.0f), 0xffc00000u, 0x80000000u, 0xff800000u);
}

TEST_F(ScalarArithmeticTest, FullProductSelectsTheHighPairBeforeTheLowPair) {
    const uint32_t bits[] = {0x7fc01234u, 0xff805678u, 0x7fc04321u, 0xffc00001u};
    float f[4];
    memcpy(f, bits, sizeof(f));
    VxMatrix a, b;
    a.Clear();
    b.Clear();
    a[0][0] = f[0];
    a[2][0] = f[1];
    a[3][0] = f[2];
    b[0].Set(1, 1, 1, 1);
    b[1].Set(1, 1, f[3], 1);
    Vx3DMultiplyMatrix4(b, a, b);
    uint32_t high, left;
    memcpy(&high, &b[0][0], sizeof(high));
    memcpy(&left, &b[1][0], sizeof(left));
    EXPECT_EQ(0xffc05678u, high);
    EXPECT_EQ(bits[3], left);
}

TEST_F(ScalarArithmeticTest, BoxCornersAddTheZEdgeBeforeTheYEdge) {
    VxBbox box(VxVector(0.0f), VxVector(1.0f));
    VxMatrix m;
    m.Clear();
    m[1][0] = -1;
    m[2][0] = 1.0f / 16777216;
    m[3][0] = 1;
    VxVector points[8];
    box.TransformTo(points, m);
    EXPECT_EQ(0.0f, points[3].x);
    EXPECT_EQ(0.0f, points[7].x);
}

TEST_F(ScalarArithmeticTest, BoxCornersKeepTheFirstUnorderedPointProduct) {
    const uint32_t bits[] = {0xff801234u, 0x7fc05678u, 0x7f800000u};
    float f[3];
    memcpy(f, bits, sizeof(f));
    VxBbox box(VxVector(0.0f), VxVector(1.0f));
    VxMatrix m;
    m.Clear();
    m[0].Set(f[0], 0, f[2], 0);
    m[1].Set(f[1], f[1], 0, 0);
    m[3].Set(0, 0, f[1], 1);
    VxVector points[8];
    box.TransformTo(points, m);
    CheckVectorBits(points[0], 0xffc01234u, bits[1], 0xffc00000u);
}

TEST_F(ScalarArithmeticTest, PointAndDirectionPreserveTheirStorageBoundaries) {
    const float halfUlp = 1.0f / 16777216.0f;
    VxMatrix m;
    m.Clear();
    m[0].Set(1, 1, -0.0f);
    m[1].Set(0, halfUlp, -0.0f);
    m[2].Set(halfUlp, halfUlp, -0.0f);
    m[3].Set(halfUlp, 0, 0);
    const VxVector input(1, 1, 1);
    VxVector direction = input, point = input;
    Vx3DRotateVector(&direction, m, &direction);
    Vx3DMultiplyMatrixVector(&point, m, &point);
    // The emulated instructions round each addition. Native transforms
    // accumulate in double and round once when storing the coordinate.
    const float rounded = VXMATH_ENABLE_X87_EMULATION ? 1.0f : 1.0f + 2 * halfUlp;
    EXPECT_EQ(1.0f, direction.x);
    EXPECT_EQ(rounded, direction.y);
    EXPECT_EQ(rounded, point.x);
    EXPECT_EQ(rounded, point.y);
    uint32_t directionBits, pointBits;
    memcpy(&directionBits, &direction.z, sizeof(directionBits));
    memcpy(&pointBits, &point.z, sizeof(pointBits));
    EXPECT_EQ(0x80000000u, directionBits);
    EXPECT_EQ(0u, pointBits);

    // The translation row groups (z + translation) before adding (x + y).
    VxMatrix right = VxMatrix::Identity(), product;
    right[3].Set(1, 1, 1);
    Vx3DMultiplyMatrix(product, m, right);
    EXPECT_EQ(1.0f + 2 * halfUlp, product[3][0]);
    Vx3DMultiplyMatrix(right, m, right);
    EXPECT_EQ(1.0f + 2 * halfUlp, right[3][0]);
}

TEST_F(ScalarArithmeticTest, EnvironmentInitializationIsIdempotentAndPreservesUnrelatedControlBits) {
    VxSetFPUControlWord(static_cast<XWORD>(VxGetFPUControlWord() | 0x0f00));
    const XWORD selected = VxGetFPUControlWord();
    const XWORD expected = static_cast<XWORD>((selected & 0xf0ff) | 0x003f);
    VxInitializeMathEnvironment();
    EXPECT_EQ(expected, VxGetFPUControlWord());
    VxInitializeMathEnvironment();
    EXPECT_EQ(expected, VxGetFPUControlWord());
}

TEST_F(ScalarArithmeticTest, ScalarOperationsComposeWithoutKnowingTheirRepresentation) {
    const XWORD precisions[] = {0, 0x0200, 0x0300};
    for (XWORD precision : precisions) {
        VxSetFPUControlWord(static_cast<XWORD>((VxGetFPUControlWord() & ~0x0300) | precision));
        const VxScalarContext math;
        const VxScalar one = math.Load(1);
        const VxScalar two = one + one;
        const VxScalar nine = math.Load(9);
        const VxScalar root = nine.SquareRoot();
        EXPECT_EQ(3, root.ToFloat());
        EXPECT_EQ(8, (nine - one).ToFloat());
        EXPECT_EQ(4.5f, (nine / two).ToFloat());
        EXPECT_EQ(6, (root * two).ToFloat());
        EXPECT_EQ(-3, (-root).ToFloat());
        EXPECT_EQ(3, (-root).Absolute().ToFloat());
        EXPECT_EQ(VXSCALAR_LESS, one.Compare(two));
        EXPECT_EQ(VXSCALAR_GREATER, two.Compare(one));
        EXPECT_EQ(VXSCALAR_EQUAL, one.Compare(one));
    }
}

TEST_F(ScalarArithmeticTest, ScalarLoadsPreserveIntegerAndDoubleValuesUntilStorage) {
    const XWORD precisions[] = {0, 0x0200, 0x0300};
    for (XWORD precision : precisions) {
        VxSetFPUControlWord(static_cast<XWORD>((VxGetFPUControlWord() & ~0x0300) | precision));
        const VxScalarContext math;
        const VxScalar integer = math.Load(int32_t(16777217));
        EXPECT_EQ(16777217.0, integer.ToDouble());
        EXPECT_EQ(16777216.0f, integer.ToFloat());
        const double precise = 1.0000000000000002;
        const VxScalar value = math.Load(precise);
        EXPECT_EQ(precise, value.ToDouble());
        EXPECT_EQ(1.0f, value.ToFloat());
    }
}

#if VXMATH_ENABLE_X87_EMULATION
TEST_F(ScalarArithmeticTest, ScalarSequenceKeepsItsInitialPrecisionWhenTheThreadEnvironmentChanges) {
    VxSetFPUControlWord(0x007f);
    const VxScalarContext narrow;
    VxSetFPUControlWord(0x037f);
    const VxScalarContext wide;
    const VxScalar base = narrow.Load(16777216);
    EXPECT_EQ(0, (base + 1 - base).ToFloat());
    EXPECT_EQ(1, (wide.Load(16777216) + 1 - 16777216).ToFloat());
}
#endif

TEST_F(ScalarArithmeticTest, ScalarStoreRoundsIntermediateResultsToFloat) {
    const XWORD precisions[] = {0x0200, 0x0300};
    for (int i = 0; i < 2; ++i) {
        VxSetFPUControlWord(static_cast<XWORD>(0x007f | precisions[i]));
        const VxScalarContext math;
        const VxScalar coefficient = math.Load(4.16666651f) * 0.001f;
        const float result = (coefficient * 7).ToFloat();
        const float rounded = (math.Load(coefficient.ToFloat()) * 7).ToFloat();
        EXPECT_EQ(0.02916666679084301f, result);
        EXPECT_NE(result, rounded);
    }
}

TEST_F(ScalarArithmeticTest, ExpressionsPreserveOperandOrderAndStorageBoundaries) {
    const VxScalarContext math;
    const VxScalar base = math.Load(16777216);
    const VxScalar sum = base + 1;
    EXPECT_EQ(1.0, (sum - base).ToDouble());
    EXPECT_EQ(0.0, (sum.ToFloat() - base).ToDouble());
    EXPECT_EQ(-1.0, (16777216.0 - sum).ToDouble());
    EXPECT_EQ(0.25, (2 / math.Load(8.0f)).ToDouble());
    EXPECT_EQ(1.0000000000000002, (1.0000000000000002 * math.Load(1)).ToDouble());

    VxScalar value = math.Load(4);
    value += 2.0f;
    value *= math.Load(3);
    value -= 6.0;
    value /= 3;
    EXPECT_EQ(2.0, (-value).Absolute().SquareRoot().ToDouble());
    EXPECT_TRUE(4 == value && value == 4.0f && value != 3 && 3 != value);
    EXPECT_TRUE(3 < value && value > 3 && 5 > value && value < 5);
    EXPECT_TRUE(4 <= value && value >= 4 && 4 >= value && value <= 4);
    EXPECT_FALSE(5 <= value || value >= 5 || 3 >= value || value <= 3);
}

TEST_F(ScalarArithmeticTest, ExpressionPrecisionIsIndependentOfTheStoreWidth) {
    const VxScalar value = VxScalarContext().Load(9007199254740992.0);
    const VxScalar sum = value + 1;
    EXPECT_EQ(9007199254740992.0, sum.ToDouble());
#if VXMATH_ENABLE_X87_EMULATION
    EXPECT_EQ(1.0f, (sum - value).ToFloat());
#else
    EXPECT_EQ(0.0f, (sum - value).ToFloat());
#endif
}

TEST_F(ScalarArithmeticTest, ExpressionsPreserveSignedZeroAndUnorderedRelations) {
    const VxScalarContext math;
    const VxScalar zero = math.Load(0);
    const float negative = (-zero).ToFloat();
    uint32_t bits;
    memcpy(&bits, &negative, sizeof(bits));
    EXPECT_EQ(0x80000000u, bits);
    EXPECT_TRUE(-zero == zero);
    const VxScalar nan = zero / zero;
    EXPECT_EQ(VXSCALAR_UNORDERED, nan.Compare(zero));
    EXPECT_TRUE(nan != nan && 0 != nan);
    EXPECT_FALSE(nan == 0 || nan < 0 || nan > 0 || nan <= 0 || nan >= 0);
    EXPECT_FALSE(0 == nan || 0 < nan || 0 > nan || 0 <= nan || 0 >= nan);
}

TEST_F(ScalarArithmeticTest, ExpressionsMatchReferenceInEveryArithmeticMode) {
    const XWORD precisions[] = {0, 0x0200, 0x0300};
    for (int p = 0; p < 3; ++p) {
        for (int r = 0; r < 4; ++r) {
            const XWORD word = static_cast<XWORD>(0x007f | precisions[p] | (r << 10));
            VxSetFPUControlWord(word);
            const VxScalarContext math;
            VxSetFPUControlWord(0x037f);
            const VxScalar one = math.Load(1);
            const VxScalar root = (one / 3 + 1.0f).SquareRoot();
            const VxScalar result = root * root - 1.0;
#if VXMATH_ENABLE_X87_EMULATION
            VxFloatContext reference;
            VxFloatInitContext(reference, word);
            const VxFloat80 a = VxFloat80Load(reference, 1);
            const VxFloat80 b = VxFloat80Load(reference, 3);
            const VxFloat80 third = VxFloat80Divide(reference, a, b);
            const VxFloat80 expectedRoot = VxFloat80SquareRoot(reference, VxFloat80Add(reference, third, a));
            const VxFloat80 square = VxFloat80Multiply(reference, expectedRoot, expectedRoot);
            const VxFloat80 expected = VxFloat80Subtract(reference, square, a);
            EXPECT_EQ(VxFloat80StoreFloat(reference, expected), result.ToFloat());
            EXPECT_EQ(VxFloat80StoreDouble(reference, expected), result.ToDouble());
            const VxFloat80 negative = VxFloat80Divide(reference, VxFloat80Negate(reference, a), b);
            EXPECT_EQ(VxFloat80StoreFloat(reference, negative), (-one / 3).ToFloat());
            EXPECT_EQ(VxFloat80StoreFloat(reference, VxFloat80Negate(reference, third)), (-(one / 3)).ToFloat());
#else
            // Round each native operation to double. An IA32 caller can
            // otherwise keep the square in an extended register across -1.
            const volatile double third = 1.0 / 3.0;
            const volatile double sum = third + 1.0;
            const volatile double expectedRoot = sqrt(sum);
            const volatile double square = expectedRoot * expectedRoot;
            const double expected = square - 1.0;
            EXPECT_EQ((float)expected, result.ToFloat());
            EXPECT_EQ(expected, result.ToDouble());
            EXPECT_EQ((float)(-1.0 / 3.0), (-one / 3).ToFloat());
            EXPECT_EQ((float)(-1.0 / 3.0), (-(one / 3)).ToFloat());
#endif
        }
    }
}

#if VXMATH_ENABLE_X87_EMULATION
TEST_F(ScalarArithmeticTest, StoredValuesKeepTheirModeAndFloat80AccumulatesExceptionsIndependently) {
    VxSetFPUControlWord(0x0b7f);
    const VxScalar wide = VxScalarContext().Load(16777217);
    VxSetFPUControlWord(0x007f);
    EXPECT_EQ(1.0, (wide - 16777216).ToDouble());
    EXPECT_EQ(16777218.0f, wide.ToFloat());
    VxFloatContext reference;
    VxFloatInitContext(reference, VXFLOAT_PRECISION_64, VXFLOAT_ROUND_UP);
    const VxFloat80 value = VxFloat80Load(reference, 16777217);
    EXPECT_EQ(0u, VxFloatGetExceptionFlags(reference));
    EXPECT_EQ(wide.ToFloat(), VxFloat80StoreFloat(reference, value));
    VxFloat80Divide(reference, value, VxFloat80Load(reference, 0));
    EXPECT_EQ(VXFLOAT_EXCEPTION_INEXACT_RESULT | VXFLOAT_EXCEPTION_DIVISION_BY_ZERO,
              VxFloatGetExceptionFlags(reference));
}
#endif

TEST_F(ScalarArithmeticTest, NormalizationAppliesTheRequestedSignedLength) {
    const VxVector direction(6, 8, 0);
    const VxVector result = Normalize(direction, -5);
    EXPECT_EQ(-3, result.x);
    EXPECT_EQ(-4, result.y);
    EXPECT_EQ(0, result.z);
    EXPECT_EQ(6, direction.x);
    EXPECT_EQ(8, direction.y);
    const VxVector rounded = Normalize(VxVector(-12, 9, 0), 30);
#if VXMATH_ENABLE_X87_EMULATION
    EXPECT_EQ(-24.000001907348633f, rounded.x);
#else
    EXPECT_EQ(-24, rounded.x);
#endif
    EXPECT_EQ(18, rounded.y);
}

TEST_F(ScalarArithmeticTest, NormalizationPreservesZeroOverflowAndUnderflowResults) {
    const VxVector zero = Normalize(VxVector(0, 0, 0), 4);
    const VxVector huge = Normalize(VxVector(0, 1e20f, 0), 2);
    const VxVector tiny = Normalize(VxVector(-1e-30f, 0, 0), 3);
#if VXMATH_ENABLE_X87_EMULATION
    EXPECT_NE(zero.x, zero.x);
    EXPECT_NE(zero.y, zero.y);
    EXPECT_NE(zero.z, zero.z);
    EXPECT_EQ(0, huge.y);
    EXPECT_LT(tiny.x, -1e38f);
    EXPECT_NE(tiny.y, tiny.y);
    EXPECT_NE(tiny.z, tiny.z);
#else
    EXPECT_EQ(0, zero.x);
    EXPECT_EQ(0, zero.y);
    EXPECT_EQ(0, zero.z);
    EXPECT_EQ(2, huge.y);
    EXPECT_EQ(-3, tiny.x);
    EXPECT_EQ(0, tiny.y);
    EXPECT_EQ(0, tiny.z);
#endif
}

TEST_F(ScalarArithmeticTest, CrossProductSubtractsBeforeStoringComponents) {
    const VxVector a(4097, 4096, 0);
    const VxVector b(4098, 4097, 0);
    // Both products round to 16785408 in binary32.
    const VxVector normal = Vx3DCrossProduct(a, b);
    EXPECT_EQ(0.0f, normal.x);
    EXPECT_EQ(0.0f, normal.y);
    EXPECT_EQ(1.0f, normal.z);
    EXPECT_EQ(-1.0f, Vx3DCrossProduct(b, a).z);
}

TEST_F(ScalarArithmeticTest, VectorLengthStoresTheSquaredLengthBeforeTakingTheRoot) {
    const VxVector axis(1.0f, 0.0004f, 0.0f);
    EXPECT_EQ(1.0f, Vx3DVectorLength(axis));
    EXPECT_EQ(0.0f, Vx3DVectorLength(VxVector(0, 0, 0)));
}

TEST_F(ScalarArithmeticTest, NormalizationStoresTheReciprocalAndUnitVectorBeforeScaling) {
    const VxVector axis(-12, 9, 0);
    const VxVector scaled = Vx3DNormalizeVector(axis, 30);
    EXPECT_EQ(-24.0000019073486328125f, scaled.x);
    EXPECT_EQ(18.0f, scaled.y);
    EXPECT_EQ(0.0f, scaled.z);
    const VxVector reversed = Vx3DNormalizeVector(axis, -30);
    EXPECT_EQ(-scaled.x, reversed.x);
    EXPECT_EQ(-scaled.y, reversed.y);
}
