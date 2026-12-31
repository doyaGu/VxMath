#include <gtest/gtest.h>
#include "VxFloat80.h"
#include "VxBbox.h"
#include "VxMatrix.h"
#include "VxFPUControlWord.h"
#include "VxParameterMath.h"
#include "../../src/VxOBBOverlap.h"
#define VX_OBB_OBB_NATIVE_PROBE
#include "../VxMath/ObbIntersectionReferenceTest.cpp"
#undef VX_OBB_OBB_NATIVE_PROBE
#if (X87_CERT_SSE2 && !defined(__wasm__)) || X87_CERT_NEON
#include "../VxMath/SharedLibraryFloatingControl.h"
#endif
#include <fenv.h>
#include <float.h>
#include <string.h>

struct RestoreControl {
    XWORD word = VxGetFPUControlWord();
    ~RestoreControl() {
        VxSetFPUControlWord(word);
    }
};

TEST(Float80Arithmetic, RotationDiagonalCancellationAtEveryPrecisionAndRounding) {
    RestoreControl restore;
    // Original Win32 VxMath, SSE normalization. The two terms in m00 nearly
    // cancel. Even the 53-bit and 64-bit results differ after the float store.
    const XWORD precision[] = {0x007f, 0x027f, 0x037f};
    const uint32_t expected[4][3] = {
        {0xb1000000, 0x2fd5eb32, 0x2fd5eb31},
        {0x80000000, 0x2fd5eb31, 0x2fd5eb31},
        {0x31800000, 0x31180f76, 0x31180f76},
        {0x31800000, 0x31180f75, 0x31180f75}
    };
    for (int mode = 0; mode < 4; ++mode) {
        for (int i = 0; i < 3; ++i) {
            const XWORD word = (XWORD)(precision[i] | (mode << 10));
            VxSetFPUControlWord(word);
            VxMatrix matrix;
            Vx3DMatrixFromRotation(matrix, VxVector(0.1462f, 1.0f, 0.0f), 1.592178702f);
            uint32_t bits;
            memcpy(&bits, &matrix[0][0], sizeof(bits));
            EXPECT_EQ(expected[mode][i], bits) << word;
            EXPECT_EQ(word, VxGetFPUControlWord());
        }
    }
}

TEST(Float80Arithmetic, RotationStoresAtAngleReductionBoundaries) {
    RestoreControl restore;
    // Original Win32 VxMath, SSE normalization. Each pair gives the 24-bit
    // result followed by the common 53/64-bit result.
    const XWORD precision[] = {0x007f, 0x027f, 0x037f};
    const VxVector axis(0.000244140625f, 1.0f, -2.0f);
    const struct {
        float angle;
        uint32_t m12[2], m21[2];
    } cases[] = {
        {-4096.0f, {0xbda0a74f, 0xbda0a74f}, {0xbda0633d, 0xbda0633e}},
        {1.57079637f, {0xbecccab0, 0xbecccab0}, {0xbeccae12, 0xbeccae12}},
        {4096.0f, {0xbda0633d, 0xbda0633e}, {0xbda0a74f, 0xbda0a74f}},
        {4097.0f, {0xbcd5fd71, 0xbcd5fd71}, {0xbcd55ac9, 0xbcd55ac8}},
        {0.000244140625f, {0xb2e4f000, 0xb2e4f000}, {0x32e4f000, 0x32e4f000}}
    };
    for (int i = 0; i < 3; ++i) {
        VxSetFPUControlWord(precision[i]);
        for (unsigned j = 0; j < sizeof(cases) / sizeof(cases[0]); ++j) {
            VxMatrix matrix;
            Vx3DMatrixFromRotation(matrix, axis, cases[j].angle);
            uint32_t m12, m21;
            memcpy(&m12, &matrix[1][2], sizeof(m12));
            memcpy(&m21, &matrix[2][1], sizeof(m21));
            EXPECT_EQ(cases[j].m12[i != 0], m12) << precision[i] << ',' << j;
            EXPECT_EQ(cases[j].m21[i != 0], m21) << precision[i] << ',' << j;
        }
    }
}

TEST(Float80Arithmetic, RotationCosineNearFloatMidpoint) {
    RestoreControl restore;
    // Original Win32 VxMath. A one-ulp change in cos(angle) changes m11
    // at all three precisions, while m21 only distinguishes register precision.
    const XWORD precision[] = {0x007f, 0x027f, 0x037f};
    const VxVector axis(4.22052908f, 0.09682887f, 0.54278433f);
    for (int i = 0; i < 3; ++i) {
        VxSetFPUControlWord(precision[i]);
        VxMatrix matrix;
        Vx3DMatrixFromRotation(matrix, axis, 0.1983552724f);
        const uint32_t expected[3][3] = {
            {0x3f7fea43, 0xbcca3883, 0x3be41dfe},
            {0x3cd17769, 0x3f7afba3, 0xbe480399},
            {0xbb034d61, i == 0 ? 0x3e48216bu : 0x3e48216au, 0x3f7b0fde}
        };
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                uint32_t bits;
                memcpy(&bits, &matrix[r][c], sizeof(bits));
                EXPECT_EQ(expected[r][c], bits) << precision[i] << ',' << r << ',' << c;
            }
        }
    }
}

TEST(Float80Arithmetic, EulerRetainsThirdCosineInRegister) {
    RestoreControl restore;
    const XWORD precision[] = {0x007f, 0x027f, 0x037f};
    for (int i = 0; i < 3; ++i) {
        VxSetFPUControlWord(precision[i]);
        VxMatrix matrix;
        // The Win32 result changes to 0x3e86e156 if cos(z) is stored early.
        Vx3DMatrixFromEulerAngles(matrix, 0.785398185f, 1598.2854f, -1.9525044f);
        uint32_t bits;
        memcpy(&bits, &matrix[0][0], sizeof(bits));
        EXPECT_EQ(0x3e86e157u, bits) << precision[i];
        Vx3DMatrixFromEulerAngles(matrix, 1.57079637f, -570.1990356f, 2.41575551f);
        memcpy(&bits, &matrix[2][2], sizeof(bits));
        EXPECT_EQ(0x2bbe989cu, bits) << precision[i];
    }
}

TEST(Float80Arithmetic, PrecisionAndBinary32StoresRemainSeparate) {
    const VxFloatPrecision precisions[] = {VXFLOAT_PRECISION_24, VXFLOAT_PRECISION_53, VXFLOAT_PRECISION_64};
    for (VxFloatPrecision precision : precisions) {
        VxFloatContext arithmetic;
        VxFloatInitContext(arithmetic, precision);
        const VxFloat80 wide =
            VxFloat80Add(arithmetic, VxFloat80Load(arithmetic, 16777216.0f), VxFloat80Load(arithmetic, 1.0f));
        EXPECT_EQ(16777216.0f, VxFloat80StoreFloat(arithmetic, wide));
        EXPECT_EQ(precision == VXFLOAT_PRECISION_24 ? 16777216.0 : 16777217.0, VxFloat80StoreDouble(arithmetic, wide));
    }
}

// MPFR's 256-bit lower/upper bounds both round to this extended midpoint.
// The following FLOAT store breaks the tie toward the even significand.
TEST(Float80Arithmetic, ArctangentRegisterAndFloatStore) {
    struct Pair { uint32_t y, x; };
    const Pair pairs[] = {{0x005fbe61, 0x804dcc3f}, {0x4abf7cc2, 0xca9b987e}, {0x7ebf7cc2, 0xfe9b987e}};
    for (const Pair &pair : pairs) {
        for (uint32_t sign : {0u, 0x80000000u}) {
            const uint32_t yWord = pair.y ^ sign;
            float y, x;
            memcpy(&y, &yWord, sizeof(y));
            memcpy(&x, &pair.x, sizeof(x));
            VxFloatContext fp;
            VxFloatInitContext(fp, VXFLOAT_PRECISION_24);
            const auto angle = VxFloat80Arctangent(fp, VxFloat80Load(fp, y), VxFloat80Load(fp, x));
            EXPECT_EQ(0x4000u | (sign >> 16), angle.SignExponent);
            EXPECT_EQ(UINT64_C(0x9033a18000000000), angle.Significand);
            const float result = VxFloat80StoreFloat(fp, angle);
            uint32_t resultWord;
            memcpy(&resultWord, &result, sizeof(resultWord));
            EXPECT_EQ(sign | 0x401033a2u, resultWord);
        }
    }
}

TEST(Float80Arithmetic, RoundingAndExceptionStatusAreExplicit) {
    VxFloatContext down;
    VxFloatInitContext(down, VXFLOAT_PRECISION_24, VXFLOAT_ROUND_DOWN);
    VxFloatContext up;
    VxFloatInitContext(up, VXFLOAT_PRECISION_24, VXFLOAT_ROUND_UP);
    EXPECT_EQ(16777216.0f, VxFloat80StoreFloat(
                               down, VxFloat80Add(down, VxFloat80Load(down, 16777216.0f), VxFloat80Load(down, 1.0f))));
    EXPECT_EQ(16777218.0f,
              VxFloat80StoreFloat(up, VxFloat80Add(up, VxFloat80Load(up, 16777216.0f), VxFloat80Load(up, 1.0f))));
    const VxFloat80 infinity = VxFloat80Divide(down, VxFloat80Load(down, 1.0f), VxFloat80Load(down, 0.0f));
    EXPECT_EQ(VXFLOAT_GREATER, VxFloat80Compare(down, infinity, VxFloat80Load(down, DBL_MAX)));
    EXPECT_NE(0u, VxFloatGetExceptionFlags(down) & VXFLOAT_EXCEPTION_DIVISION_BY_ZERO);
    VxFloatClearExceptionFlags(down);
    EXPECT_EQ(0u, VxFloatGetExceptionFlags(down));
}

TEST(Float80Arithmetic, ExtendedEncodingPreservesTheExponentRange) {
    VxFloatContext arithmetic;
    VxFloatInitContext(arithmetic);
    const VxFloat80 huge =
        VxFloat80Multiply(arithmetic, VxFloat80Load(arithmetic, DBL_MAX), VxFloat80Load(arithmetic, 2.0));
    unsigned char bytes[10];
    VxFloat80ToBytes(huge, bytes);
    const VxFloat80 decoded = VxFloat80FromBytes(bytes);
    EXPECT_EQ(huge.Significand, decoded.Significand);
    EXPECT_EQ(huge.SignExponent, decoded.SignExponent);
    EXPECT_EQ(DBL_MAX,
              VxFloat80StoreDouble(arithmetic, VxFloat80Divide(arithmetic, decoded, VxFloat80Load(arithmetic, 2.0))));
}

TEST(Float80Arithmetic, OriginalVectorStoresDetermineScaleAndHingeAxes) {
    RestoreControl restore;
    const XWORD precisions[] = {0x0200, 0x0300};
    for (XWORD precision : precisions) {
        VxSetFPUControlWord(static_cast<XWORD>(0x007f | precision));
        const VxVector rotated(.9848077297f, .1736481637f, 0);
        EXPECT_EQ(.9999999403953552f, Magnitude(rotated));
        const float hinges[3][4] = {{-.963630438f, .267238319f, -.963630438f, .267238319f},
                                    {.968147635f, .250380158f, .968147576f, .250380129f},
                                    {-.965925813f, .258819014f, -.965925813f, .258819014f}};
        for (int hinge = 0; hinge < 3; ++hinge) {
            const VxVector normalized = Normalize(VxVector(hinges[hinge][0], 0, hinges[hinge][1]));
            EXPECT_EQ(hinges[hinge][2], normalized.x);
            EXPECT_EQ(0, normalized.y);
            EXPECT_EQ(hinges[hinge][3], normalized.z);
        }
        const VxVector axis(-12, 9, 0);
        EXPECT_EQ(-24.000001907348633f, (Normalize(axis) * 30).x);
    }
}

TEST(Float80Arithmetic, OriginalParentInverseWorksAtEveryPrecision) {
    RestoreControl restore;
    const XWORD precisions[] = {0x0000, 0x0200, 0x0300};
    const float expected[3][3][3] = {
        {{1, 0, 3.55271368e-15f}, {0, 1, -4.37123889e-14f}, {-3.55271368e-15f, 4.37113894e-14f, 1}},
        {{1, 1.13686838e-13f, 0}, {1.13686838e-13f, 1, -4.37123922e-14f}, {-3.55271368e-15f, 4.3711386e-14f, 1}},
        {{1, 1.13686838e-13f, 0}, {1.13686838e-13f, 1, -4.37123922e-14f}, {-3.55271368e-15f, 4.3711386e-14f, 1}}};
    for (int p = 0; p < 3; ++p) {
        VxSetFPUControlWord(static_cast<XWORD>(0x007f | precisions[p]));
        VxMatrix pose = VxMatrix::Identity(), inverse = VxMatrix::Identity(), local;
        pose[0].Set(-4.37110828e-08f, 9.99992949e-07f, 0.999992967f);
        pose[1].Set(9.99992949e-07f, 0.999992967f, 9.99992949e-07f);
        pose[2].Set(-0.999992967f, 9.99992949e-07f, -4.37110828e-08f);
        Vx3DInverseMatrix(inverse, pose);
        Vx3DMultiplyMatrix(local, inverse, pose);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                EXPECT_EQ(expected[p][r][c], local[r][c]) << p << ',' << r << ',' << c;
    }
}

TEST(Float80Arithmetic, MatrixProductFourthColumnFollowsTheOriginalBranches) {
    const float left[2][4] = {{0, 0, 0, 1}, {2, 3, 4, 5}};
    const uint32_t expected[2][4] = {{0x80000000u, 0, 0x80000000u, 0x3f800000u},
                                     {0xc1100000u, 0x41a00000u, 0xc1a00000u, 0x3f800000u}};
    const uint32_t constant[4] = {0, 0, 0, 0x3f800000u};
    for (int sample = 0; sample < 2; ++sample) {
        VxMatrix a = VxMatrix::Identity(), b = VxMatrix::Identity(), separate;
        for (int row = 0; row < 4; ++row)
            a[row][3] = left[sample][row];
        b[0].Set(-1, -1, -1);
        b[1].Set(1, 2, 3);
        b[2].Set(-1, -2, -3);
        b[3].Set(-1, -1, -1);
        VxMatrix aliasLeft = a, aliasRight = b;
        Vx3DMultiplyMatrix(separate, a, b);
        Vx3DMultiplyMatrix(aliasLeft, aliasLeft, b);
        Vx3DMultiplyMatrix(aliasRight, a, aliasRight);
        for (int row = 0; row < 4; ++row) {
            EXPECT_EQ(0, memcmp(&separate[row][3], &expected[sample][row], sizeof(float))) << sample << ',' << row;
            EXPECT_EQ(0, memcmp(&aliasLeft[row][3], &constant[row], sizeof(float))) << sample << ',' << row;
            EXPECT_EQ(0, memcmp(&aliasRight[row][3], &constant[row], sizeof(float))) << sample << ',' << row;
        }
    }
}

TEST(Float80Arithmetic, InverseCofactorNegationPreservesSignedZerosAtEveryRounding) {
    RestoreControl restore;
    const XWORD roundingModes[] = {0x0000, 0x0400, 0x0800, 0x0c00};
    for (XWORD rounding : roundingModes) {
        VxSetFPUControlWord(static_cast<XWORD>(0x037f | rounding));
        VxMatrix input = VxMatrix::Identity(), output;
        Vx3DInverseMatrix(output, input);
        for (int row = 0; row < 3; ++row) {
            for (int column = 0; column < 3; ++column) {
                if (row == column) continue;
                uint32_t bits;
                memcpy(&bits, &output[row][column], sizeof(bits));
                const bool negative = ((row + column) & 1) != (rounding == 0x0400);
                EXPECT_EQ(negative ? 0x80000000u : 0u, bits) << rounding << ',' << row << ',' << column;
            }
        }
    }
}

TEST(Float80Arithmetic, SavedFanBoxKeepsTheOriginalExitBoundary) {
    const float data[2][15] = {{355.334045f, 30.1296177f, -140.790283f, -0.134276867f, 0.791785657f, -0.595856667f,
                                0.937362313f, -0.0935582221f, -0.335557401f, -0.321436852f, -0.603591204f,
                                -0.729627311f, 2.00469851f, 1.99971092f, 1.99858856f},
                               {357.281708f, 27.11129f, -145.131653f, 1.0f, 1.00000284e-06f, 1.0000058e-06f,
                                1.00420334e-06f, 0.999991179f, -0.00420069788f, -9.98966925e-07f, 0.00105021556f,
                                0.999999464f, 1.00000572f, 8.00004578f, 1.00000429f}};
    VxOBB boxes[2];
    memcpy(boxes, data, sizeof(data));
    RestoreControl restore;
    VxSetFPUControlWord(0x037f);
    EXPECT_FALSE(VxOBBOverlap(boxes[0], boxes[1]));
}

TEST(Float80Arithmetic, OriginalBoxQueriesMatchAtEveryPrecision) {
    RestoreControl restore;
    const XWORD words[] = {0x007f, 0x027f, 0x037f};
    for (int mode = 0; mode < 3; ++mode) {
        VxSetFPUControlWord(words[mode]);
        const AOResults grid = OOGrid(VxOBBOverlap);
        EXPECT_EQ(51450, grid.samples);
        EXPECT_EQ(mode == 0 ? 49 : 112, grid.errors);
        EXPECT_EQ(mode == 0 ? 735904768u : 3784622691u, grid.digest);
        const AOResults wide = OOWide(VxOBBOverlap);
        EXPECT_EQ(6, wide.errors);
        EXPECT_EQ(2279203325u, wide.digest);
        EXPECT_EQ(0, OOScales(VxOBBOverlap).errors);
        EXPECT_EQ(0, OOContacts(VxOBBOverlap).errors);
        EXPECT_EQ(0, OOReparam(VxOBBOverlap).errors);
        EXPECT_EQ(0, OOCross(VxOBBOverlap).errors);
    }
}

TEST(Float80Arithmetic, VectorNormalizationPreservesOriginalRangeBoundaries) {
    RestoreControl restore;
    VxSetFPUControlWord(0x037f);
    const VxVector zero = Normalize(VxVector(0, 0, 0));
    EXPECT_NE(zero.x, zero.x);
    EXPECT_NE(zero.y, zero.y);
    EXPECT_NE(zero.z, zero.z);
    const VxVector huge = Normalize(VxVector(0, 1e20f, 0));
    EXPECT_EQ(0, huge.x);
    EXPECT_EQ(0, huge.y);
    EXPECT_EQ(0, huge.z);
    const VxVector tiny = Normalize(VxVector(-1e-30f, 0, 0));
    EXPECT_LT(tiny.x, -FLT_MAX);
    EXPECT_NE(tiny.y, tiny.y);
    EXPECT_NE(tiny.z, tiny.z);
}

TEST(Float80Arithmetic, TranscendentalOperationsShareTheSameState) {
    VxFloatContext context;
    VxFloatInitContext(context);
    const VxFloat80 zero = VxFloat80Load(context, 0.0), one = VxFloat80Load(context, 1.0);
    bool range = true;
    EXPECT_EQ(0, VxFloat80StoreDouble(context, VxFloat80Sine(context, zero, &range)));
    EXPECT_FALSE(range);
    EXPECT_EQ(1, VxFloat80StoreDouble(context, VxFloat80Cosine(context, zero)));
    EXPECT_EQ(0, VxFloat80StoreDouble(context, VxFloat80Arctangent(context, zero, one)));
    EXPECT_EQ(1, VxFloat80StoreDouble(context, VxFloat80Power2Minus1(context, one)));
    EXPECT_EQ(0, VxFloat80StoreDouble(context, VxFloat80Log2Multiply(context, one, one)));
    EXPECT_EQ(1, VxFloat80StoreDouble(context, VxFloat80Exponential(context, zero)));
    EXPECT_EQ(8, VxFloat80StoreDouble(context, VxFloat80Scale(context, one, VxFloat80Load(context, 3))));
    EXPECT_EQ(2, VxFloat80StoreDouble(context, VxFloat80RoundInteger(context, VxFloat80Load(context, 2.5))));
    EXPECT_EQ(.6931471805599453, VxFloat80StoreDouble(context, VxFloat80NaturalLogarithmOfTwo(context)));
    EXPECT_EQ(1.4426950408889634, VxFloat80StoreDouble(context, VxFloat80Logarithm2OfE(context)));
}

static uint32_t FloatBits(float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

TEST(Float80Arithmetic, ThreeComponentTransformsIgnoreSignalingNaNsOutsideXYZ) {
    const uint32_t signaling = 0x7f800001u;
    VxMatrix matrix = VxMatrix::Identity();
    for (int i = 0; i < 4; ++i)
        memcpy(&matrix[i][3], &signaling, sizeof(signaling));
    VxVector point(1, 2, 3), direction = point;
#ifdef FE_INVALID
    fenv_t saved;
    ASSERT_EQ(0, feholdexcept(&saved));
#endif
    Vx3DMultiplyMatrixVector(&point, matrix, &point);
    Vx3DMultiplyMatrixVectorMany(&point, matrix, &point, 1, sizeof(point));
    memcpy(&matrix[3][0], &signaling, sizeof(signaling));
    Vx3DRotateVector(&direction, matrix, &direction);
    Vx3DRotateVectorMany(&direction, matrix, &direction, 1, sizeof(direction));
#ifdef FE_INVALID
    const int invalid = fetestexcept(FE_INVALID);
    EXPECT_EQ(0, fesetenv(&saved));
    EXPECT_EQ(0, invalid);
#endif
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(float(i + 1), point[i]);
        EXPECT_EQ(float(i + 1), direction[i]);
    }
}

// Recorded with the original Win32 SSE exports. The XYZ batch adds
// translation after Y, the XYZW batch after X, and the single point last.
static void CheckBatchTransforms() {
    const float large = 1073741824.0f;
    VxMatrix m;
    m[0].Set(large, large, -0.0f, large);
    m[1].Set(1, -large, -0.0f, -large);
    m[2].Set(-large, 1, -0.0f, 1);
    m[3].Set(1, 1, 0, 1);
    const VxVector inputs[] = {VxVector(1, 1, 1), VxVector(1, 1, 1)};
    VxVector points[2], directions[2];
    VxVector4 output[2];
    VxVector single;
    Vx3DMultiplyMatrixVector(&single, m, inputs);
    EXPECT_EQ(1.0f, single.x);
    Vx3DMultiplyMatrixVectorMany(points, m, inputs, 2, sizeof(VxVector));
    Vx3DRotateVectorMany(directions, m, inputs, 2, sizeof(VxVector));
    VxStridedData src(points, sizeof(VxVector)), dst(output, sizeof(VxVector4));
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(0u, FloatBits(points[i].x));
        EXPECT_EQ(2.0f, points[i].y);
        EXPECT_EQ(0u, FloatBits(points[i].z));
        EXPECT_EQ(0u, FloatBits(directions[i].x));
        EXPECT_EQ(1.0f, directions[i].y);
        EXPECT_EQ(0x80000000u, FloatBits(directions[i].z));
        points[i] = inputs[i];
    }
    Vx3DMultiplyMatrixVector4Strided(&dst, &src, m, 2);
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(0u, FloatBits(output[i].x));
        EXPECT_EQ(1.0f, output[i].y);
        EXPECT_EQ(0u, FloatBits(output[i].z));
        EXPECT_EQ(1.0f, output[i].w);
    }

    const uint32_t bits[] = {0x80000001u, 0x71800000u, 0x20000000u, 0x1e000000u};
    float f[4];
    memcpy(f, bits, sizeof(f));
    m.Clear();
    m[0].Set(f[0], 0, 0, f[0]);
    m[1].Set(0, f[2], 0, 0);
    m[2].Set(0, 0, f[1], 0);
    points[0].Set(f[1], f[3], f[0]);
    Vx3DMultiplyMatrixVector4Strided(&dst, &src, m, 1);
    EXPECT_EQ(0xa7000000u, FloatBits(output[0].w));
    VxStridedData rotated(directions, sizeof(VxVector));
    Vx3DRotateVectorStrided(&rotated, &src, m, 1);
    Vx3DMultiplyMatrixVectorStrided(&src, &src, m, 1);
    const uint32_t expected[] = {0xa7000000u, 0x00080000u, 0xa7000000u};
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(expected[i], FloatBits(points[0][i]));
        EXPECT_EQ(expected[i], FloatBits(directions[0][i]));
        EXPECT_EQ(expected[i], FloatBits(output[0][i]));
    }
}

static void CheckTransformNaNs() {
    const uint32_t bits[] = {0x7fc11111u, 0xffc22222u, 0x7f833333u, 0xffc44444u};
    float nan[4];
    memcpy(nan, bits, sizeof(nan));
    VxMatrix m;
    m[0].Set(nan[0], 0, FLT_MAX, 0);
    m[1].Set(nan[1], nan[1], -FLT_MAX, 0);
    m[2].Set(nan[2], nan[2], 0, nan[2]);
    m[3].Set(nan[3], nan[3], 0, nan[3]);
    VxVector in(2, 2, 1), point, direction;
    VxVector4 full;
    VxStridedData src(&in, sizeof(in)), dst(&full, sizeof(full));
    Vx3DMultiplyMatrixVector4Strided(&dst, &src, m, 1);
    EXPECT_EQ(bits[0], FloatBits(full.x));
    EXPECT_EQ(bits[3], FloatBits(full.y));
    EXPECT_EQ(0xffc00000u, FloatBits(full.z));
    EXPECT_EQ(bits[3], FloatBits(full.w));
    Vx3DMultiplyMatrixVectorMany(&point, m, &in, 1, sizeof(in));
    Vx3DRotateVectorMany(&direction, m, &in, 1, sizeof(in));
    EXPECT_EQ(bits[1], FloatBits(point.y));
    EXPECT_EQ(0xffc00000u, FloatBits(point.z));
    EXPECT_EQ(0xffc00000u, FloatBits(direction.z));
    Vx3DMultiplyMatrixVector(&point, m, &in);
    Vx3DRotateVector(&direction, m, &in);
    EXPECT_EQ(0xffc00000u, FloatBits(point.z));
    EXPECT_EQ(0xffc00000u, FloatBits(direction.z));

    VxMatrix right, result;
    for (int r = 0; r < 4; ++r)
        right[r].Set(2, 2, 1, 1);
    Vx3DMultiplyMatrix(result, m, right);
    EXPECT_EQ(bits[0], FloatBits(result[0][0]));
    EXPECT_EQ(bits[1], FloatBits(result[2][0]));
    EXPECT_EQ(0x7fc33333u, FloatBits(result[3][0]));
    EXPECT_EQ(0xffc00000u, FloatBits(result[1][2]));

    // With two NaNs in a product the single transform selects the
    // matrix operand. Batches and matrix products select the input.
    memcpy(&in.x, bits + 2, sizeof(float));
    memcpy(&right[0][0], bits + 2, sizeof(float));
    Vx3DMultiplyMatrix(result, m, right);
    EXPECT_EQ(0x7fc33333u, FloatBits(result[0][0]));
    Vx3DMultiplyMatrixVector(&point, m, &in);
    EXPECT_EQ(bits[0], FloatBits(point.x));
    Vx3DMultiplyMatrixVectorMany(&in, m, &in, 1, sizeof(in));
    EXPECT_EQ(0x7fc33333u, FloatBits(in.x));
}

static void CheckPointTransformRounding() {
    // A quarter and three quarters of an ulp distinguish nearest from all
    // three directed modes. Check the original add order in the fourth row.
    VxMatrix matrix = VxMatrix::Identity();
    matrix[3].Set(3.0f / 33554432.0f, 1.0f / 33554432.0f, 0);
    VxVector point(1, 1, 0);
    Vx3DMultiplyMatrixVector(&point, matrix, &point);
    EXPECT_EQ(0x3f800001u, FloatBits(point.x));
    EXPECT_EQ(0x3f800000u, FloatBits(point.y));
    VxMatrix right = VxMatrix::Identity(), result;
    right[3].Set(1, 1, 0, 1);
    Vx3DMultiplyMatrix(result, matrix, right);
    EXPECT_EQ(0x3f800001u, FloatBits(result[3][0]));
    EXPECT_EQ(0x3f800000u, FloatBits(result[3][1]));
}

static void CheckPointTransformComponents() {
    const uint32_t bits[] = {0x80000001u, 0x71800000u}; // -2^-149 and 2^100
    float values[2];
    memcpy(values, bits, sizeof(values));
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 3; ++row) {
            VxMatrix matrix;
            matrix.Clear();
            VxVector point(0, 0, 0);
            // Only one operand is tiny. Check both positions independently.
            for (int i = 0; i < 2; ++i) {
                matrix[row][column] = values[i];
                point[row] = values[1 - i];
                VxVector direction;
                Vx3DRotateVector(&direction, matrix, &point);
                EXPECT_EQ(0xa7000000u, FloatBits(direction[column]));
                VxVector result = point;
                Vx3DMultiplyMatrixVector(&result, matrix, &result);
                EXPECT_EQ(0xa7000000u, FloatBits(result[column]));
            }
        }
        VxMatrix matrix = VxMatrix::Identity();
        matrix[3][column] = values[0];
        VxVector origin(0, 0, 0);
        Vx3DMultiplyMatrixVector(&origin, matrix, &origin);
        EXPECT_EQ(bits[0], FloatBits(origin[column]));
    }

    // A normal input and coefficient can still produce a subnormal product.
    const uint32_t factors[] = {0x20000000u, 0x1e000000u}; // 2^-63 and 2^-67
    memcpy(values, factors, sizeof(values));
    VxMatrix matrix = VxMatrix::Identity();
    matrix[0][0] = values[0];
    VxVector point(values[1], 0, 0);
    Vx3DMultiplyMatrixVector(&point, matrix, &point);
    EXPECT_EQ(0x00080000u, FloatBits(point.x));

    // Both products are normal. Their difference is 2^-128, which must
    // survive the next addition and the final store.
    const uint32_t adjacent[] = {0x0b000001u, 0x0b000000u}; // 2^-105 + 2^-128, 2^-105
    memcpy(values, adjacent, sizeof(values));
    matrix[0][0] = values[0];
    matrix[1][0] = -values[1];
    point.Set(1, 1, 0);
    Vx3DMultiplyMatrixVector(&point, matrix, &point);
    EXPECT_EQ(0x00200000u, FloatBits(point.x));
}

static void CheckGradualUnderflow() {
    // 2^-140, 2^-100, 2^100, 2^-30. Compare encodings because DAZ also affects comparisons.
    const uint32_t bits[] = {0x00000200u, 0x0d800000u, 0x71800000u, 0x30800000u};
    float f[4];
    memcpy(f, bits, sizeof(f));
    const VxVector a(0, f[0], 0), b(0, 0, f[2]);
    EXPECT_EQ(0x2b800000u, FloatBits(Vx3DCrossProduct(a, b).x));
    EXPECT_EQ(0x00080000u, FloatBits(Vx3DNormalizeVector(VxVector(1, f[1], 0), f[3]).y));

    // The square is subnormal even though both the vector and its length are normal.
    const VxVector smallAxis(f[1] / f[3], 0, 0);
    EXPECT_EQ(0x1c800000u, FloatBits(Vx3DVectorLength(smallAxis)));

    VxMatrix m = VxMatrix::Identity(), result = VxMatrix::Identity();
    m[0][0] = 1.0f / 1099511627776.0f; // 2^-40
    m[3][0] = f[0];
    Vx3DInverseMatrix(result, m);
    EXPECT_EQ(0x8d800000u, FloatBits(result[3][0]));
    // Normal inputs, but the inverse translation is -2^-130.
    m[0][0] = 1073741824.0f;
    m[3][0] = f[1];
    Vx3DInverseMatrix(result, m);
    EXPECT_EQ(0x80080000u, FloatBits(result[3][0]));
    m[3][0] = f[0];

    m[0][0] = f[2];
    m[1][1] = f[3];
    VxVector p(f[0], -f[1], 0);
    Vx3DRotateVector(&p, m, &p);
    EXPECT_EQ(0x2b800000u, FloatBits(p.x));
    EXPECT_EQ(0x80080000u, FloatBits(p.y));
    const VxVector origin(0, 0, 0);
    Vx3DMultiplyMatrixVector(&p, m, &origin);
    EXPECT_EQ(bits[0], FloatBits(p.x));
    VxMatrix n = VxMatrix::Identity();
    n[0][0] = f[0];
    n[1][1] = f[1];
    Vx3DMultiplyMatrix(result, m, n);
    EXPECT_EQ(0x2b800000u, FloatBits(result[0][0]));
    EXPECT_EQ(0x00080000u, FloatBits(result[1][1]));

    VxOBB left;
    left.m_Center = left.m_Extents = origin;
    left.m_Axis[0].Set(1, 0, 0);
    left.m_Axis[1].Set(0, 1, 0);
    left.m_Axis[2].Set(0, 0, 1);
    VxOBB right = left;
    right.m_Center.x = f[0];
    EXPECT_FALSE(VxOBBOverlap(left, right));
    left.m_Extents.x = f[0];
    EXPECT_TRUE(VxOBBOverlap(left, right));

    // A tiny extent must not hide a clear separation on another axis.
    right.m_Center.y = 1.0f;
    EXPECT_FALSE(VxOBBOverlap(left, right));
    left.m_Extents.y = 2.0f;
    EXPECT_TRUE(VxOBBOverlap(left, right));
}

static void CheckParameterSums() {
    // Add and Subtract use the parameter binding's fixed 24-bit precision.
    const uint32_t bits[] = {1, 0x007fffffu, 0x80000001u, 0x80000000u, 0x7fc00001u, 0xffc00002u, 0x7f800000u};
    float f[7];
    memcpy(f, bits, sizeof(f));
    EXPECT_EQ(0x00800000u, FloatBits(VxParameterMath::Add(f[0], f[1])));
    EXPECT_EQ(1u, FloatBits(VxParameterMath::Subtract(FLT_MIN, f[1])));
    EXPECT_EQ(0x80000001u, FloatBits(VxParameterMath::Add(f[2], 0.0f)));
    EXPECT_EQ(0x80000000u, FloatBits(VxParameterMath::Subtract(f[3], 0.0f)));
    EXPECT_EQ(0u, FloatBits(VxParameterMath::Add(f[2], f[0])));
    EXPECT_EQ(0x3f800000u, FloatBits(VxParameterMath::Add(1.0f, 1.0f / 16777216)));
    EXPECT_EQ(0x7f800000u, FloatBits(VxParameterMath::Add(FLT_MAX, FLT_MAX)));
    EXPECT_EQ(0xffc00000u, FloatBits(VxParameterMath::Subtract(f[6], f[6])));
    EXPECT_EQ(bits[5], FloatBits(VxParameterMath::Add(f[5], f[4])));
    EXPECT_EQ(bits[5], FloatBits(VxParameterMath::Subtract(f[4], f[5])));
}

static void CheckParallelBoxes() {
    VxOBB a;
    a.m_Center.Set(0, 0, 0);
    a.m_Extents.Set(1, 1, 1);
    a.m_Axis[0].Set(1, 0, 0);
    a.m_Axis[1].Set(0, 1, 0);
    a.m_Axis[2].Set(0, 0, 1);
    VxOBB b = a;
    b.m_Center.Set(2, 2, 2);
    EXPECT_TRUE(VxOBBOverlap(a, b));
    // The three parallel edge pairs have zero radius and projection.
    // The next representable center separates the boxes on the last axis.
    b.m_Center.z = 2.0f + 2 * FLT_EPSILON;
    EXPECT_FALSE(VxOBBOverlap(a, b));
}

static void CheckFullMatrixProduct() {
    const uint32_t bits[] = {1u, 0x7f800123u, 0xffc00234u, 0x7fc00345u};
    float f[4];
    memcpy(f, bits, sizeof(f));
    VxMatrix a, b;
    a.Clear();
    b.Clear();
    a[0].Set(1, f[0], FLT_MIN, FLT_MAX);
    a[1].Set(1.0f / 16777216, 0, 0, -FLT_MAX);
    a[2][0] = f[1];
    a[3][0] = f[2];
    b[0].Set(1, 1, 1, 1);
    b[1].Set(0.5f, 0.5f, 0, 0);
    b[2].Set(2, 2, 0, 0);
    b[3].Set(1, 1, f[3], 1);
    VxMatrix result;
    Vx3DMultiplyMatrix4(result, a, b);
    // The last ADDPS has Z+W as its destination. MULPS starts with B.
    EXPECT_EQ(0x7fc00123u, FloatBits(result[0][0]));
    EXPECT_EQ(bits[3], FloatBits(result[3][0]));
    EXPECT_EQ(1u, FloatBits(result[0][1]));
    EXPECT_EQ(0x00400000u, FloatBits(result[1][2]));
    EXPECT_EQ(0xffc00000u, FloatBits(result[2][3]));
    VxMatrix left = a, right = b;
    Vx3DMultiplyMatrix4(left, left, b);
    Vx3DMultiplyMatrix4(right, a, right);
    EXPECT_EQ(0, memcmp(&result, &left, sizeof(result)));
    EXPECT_EQ(0, memcmp(&result, &right, sizeof(result)));
    a[2][0] = a[3][0] = 0;
    Vx3DMultiplyMatrix4(result, a, b);
    EXPECT_EQ(0x3f800000u, FloatBits(result[0][0]));

    // Exercise both row pairs without a NaN forcing the software path.
    // A fused multiply-add leaves -epsilon squared in [2][0]. Summing
    // left to right instead of in pairs leaves -1 in [0][1].
    a[0].Set(1 + FLT_EPSILON, 16777216, 3, -0.0f);
    a[1].Set(-1, 1, 4, -0.0f);
    a[2].Set(0, -16777216, 5, -0.0f);
    a[3].Set(0, -1, 6, -0.0f);
    b[1].Set(0, 0, 1, 0);
    b[2].Set(1 - FLT_EPSILON, 1, 0, 0);
    b[3].Set(1, 2, 4, 8);
    Vx3DMultiplyMatrix4(result, a, b);
    EXPECT_EQ(0u, FloatBits(result[0][1]));
    EXPECT_EQ(5, result[1][2]);
    EXPECT_EQ(0u, FloatBits(result[2][0]));
    EXPECT_EQ(79, result[3][2]);
    EXPECT_EQ(0x80000000u, FloatBits(result[3][3]));
    left = a;
    right = b;
    Vx3DMultiplyMatrix4(left, left, b);
    Vx3DMultiplyMatrix4(right, a, right);
    EXPECT_EQ(0, memcmp(&result, &left, sizeof(result)));
    EXPECT_EQ(0, memcmp(&result, &right, sizeof(result)));

    // The last element alone requires gradual underflow.
    a[3][3] = FLT_MIN;
    b[3][3] = 0.5f;
    Vx3DMultiplyMatrix4(result, a, b);
    EXPECT_EQ(0x00400000u, FloatBits(result[3][3]));
    a[3][3] = 1;
    b[3][3] = f[0];
    Vx3DMultiplyMatrix4(result, a, b);
    EXPECT_EQ(1u, FloatBits(result[3][3]));
}

static void CheckBoxCornerStores(int precision, int rounding) {
    // Win32 VxMath.dll, TransformTo. Z precedes Y on both X faces.
    const uint32_t corner[] = {0, 0x80000000u, 0x34000000u, 0};
    const float half = 1.0f / 16777216;
    VxBbox box(VxVector(0.0f), VxVector(1.0f));
    VxVector points[8];
    VxMatrix m;
    m.Clear();
    m[1][0] = -1;
    m[2][0] = half;
    m[3][0] = 1;
    box.TransformTo(points, m);
    EXPECT_EQ(corner[rounding], FloatBits(points[3].x));
    EXPECT_EQ(corner[rounding], FloatBits(points[7].x));

    // The X edge retains its first product until the corner addition.
    box.Min.x = -half;
    m[0].Set(3, 3, 3, 0);
    m[3].Set(-3, -3, -3, 1);
    box.TransformTo(points, m);
    const uint32_t single = rounding == 2 ? 0x34800000u : 0xb4800000u;
    const uint32_t stored = rounding == 1 || rounding == 3 ? 0xb4800000u : 0;
    EXPECT_EQ(precision == 0 ? single : 0xb3800000u, FloatBits(points[4].x));
    EXPECT_EQ(precision == 0 ? single : stored, FloatBits(points[4].y));
    EXPECT_EQ(FloatBits(points[4].y), FloatBits(points[4].z));

    // At 53 bits the product is a float midpoint. The extended subtraction
    // keeps the low bit of Min.y, moving the product below that midpoint.
    const uint32_t edge[4][3] = {
        {0x3fc00002u, 0x3fc00002u, 0x3fc00001u},
        {0x3fc00000u, 0x3fc00001u, 0x3fc00001u},
        {0x3fc00003u, 0x3fc00003u, 0x3fc00003u},
        {0x3fc00000u, 0x3fc00001u, 0x3fc00001u}
    };
    const float offset = 1.0f / 2147483648.0f;
    box.Min.Set(0, offset, 0);
    box.Max.y = 16777218.0f;
    m.Clear();
    m[1][0] = 1.5f / 16777216;
    box.TransformTo(points, m);
    EXPECT_EQ(edge[rounding][precision], FloatBits(points[2].x));

    // All inputs fit the SIMD range. The double approximation cancels
    // exactly, but the original 64-bit significand retains -2^-31.
    const uint32_t opposite[4][3] = {
        {0, 0, 0xb0000000u},
        {0xbf800000u, 0xb1000000u, 0xb0000000u},
        {0, 0, 0xb0000000u},
        {0xbf800000u, 0xb1000000u, 0xb0000000u}
    };
    box.Min.Set(offset, 0, 0);
    box.Max.Set(16777216, 1, 1);
    m.Clear();
    m[0][0] = 1;
    m[3][0] = -16777216;
    box.TransformTo(points, m);
    EXPECT_EQ(opposite[rounding][precision], FloatBits(points[4].x));

    // Both ends of the bounded range and the last component of each face.
    const float lower = 1.0f / 549755813888.0f;
    const float upper = 2199023255552.0f;
    box.Min.Set(0, 0, 0);
    box.Max.Set(lower, upper, 1);
    m.Clear();
    m[0][0] = lower;
    m[1][1] = lower;
    m[2][2] = upper;
    box.TransformTo(points, m);
    EXPECT_EQ(0x18800000u, FloatBits(points[7].x));
    EXPECT_EQ(4, points[7].y);
    EXPECT_EQ(upper, points[3].z);
    EXPECT_EQ(upper, points[7].z);
    m[2][2] = FLT_MIN;
    box.Max.z = 0.5f;
    box.TransformTo(points, m);
    EXPECT_EQ(0x00400000u, FloatBits(points[7].z));
}

static void CheckUnderflowAtEveryPrecision() {
    const XWORD precision[] = {0x007f, 0x027f, 0x037f};
    for (int mode = 0; mode < 4; ++mode) {
        for (int i = 0; i < 3; ++i) {
            const XWORD word = (XWORD)(precision[i] | (mode << 10));
            SCOPED_TRACE(word);
            VxSetFPUControlWord(word);
            CheckGradualUnderflow();
            CheckParameterSums();
            CheckParallelBoxes();
            CheckBatchTransforms();
            CheckTransformNaNs();
            CheckFullMatrixProduct();
            CheckBoxCornerStores(i, mode);
            EXPECT_EQ(word, VxGetFPUControlWord() & 0x0f7f);
        }
    }
}

TEST(Float80Arithmetic, GradualUnderflowPreservesHostControl) {
    RestoreControl restore;
#if (X87_CERT_SSE2 && !defined(__wasm__)) || X87_CERT_NEON
#if X87_CERT_NEON
    const uint64_t mask = SharedLibraryFlushToZero;
    const uint64_t modes[] = {0, mask};
    const uint64_t status = 0; // FPSR is separate from FPCR.
#else
    const uint64_t mask = SharedLibraryFlushToZero | 0x40u;
    const uint64_t modes[] = {0, 0x40u, SharedLibraryFlushToZero, mask};
    const uint64_t status = 0x3fu; // MXCSR sticky exception flags.
#endif
    const uint64_t saved = SharedLibraryGetFloatingControl();
    const uint64_t step = SharedLibraryRoundingMask / 3;
    for (unsigned i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
        for (unsigned r = 0; r < 4; ++r) {
            const uint64_t control = (saved & ~(mask | SharedLibraryRoundingMask)) | modes[i] | (r * step);
            SharedLibrarySetFloatingControl(control);
            SCOPED_TRACE(control);
            EXPECT_EQ(control & ~status, SharedLibraryGetFloatingControl() & ~status);
            CheckUnderflowAtEveryPrecision();
            CheckPointTransformComponents();
            CheckPointTransformRounding();
            EXPECT_EQ(control & ~status, SharedLibraryGetFloatingControl() & ~status);
        }
    }
    SharedLibrarySetFloatingControl(saved);
#else
    CheckUnderflowAtEveryPrecision();
    CheckPointTransformComponents();
    CheckPointTransformRounding();
#endif
}
