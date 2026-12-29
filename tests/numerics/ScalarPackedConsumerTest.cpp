#include <gtest/gtest.h>

#pragma pack(push, 1)
#include "VxScalar.h"
struct ScalarPackedFollowing {
    char Prefix;
    uint32_t Value;
};
#pragma pack(pop)

#include "VxFPUControlWord.h"

TEST(ScalarPackedConsumerTest, PackedHostHeadersPreserveScalarSizeAndAlignment) {
    EXPECT_EQ(5u, sizeof(ScalarPackedFollowing));
#if VXMATH_ENABLE_X87_EMULATION
    ASSERT_EQ(16u, sizeof(VxScalar));
    ASSERT_EQ(8u, alignof(VxScalar));
    ASSERT_EQ(2u, sizeof(VxScalarContext));
    ASSERT_EQ(1u, alignof(VxScalarContext));
#else
    ASSERT_EQ(1u, sizeof(VxScalarContext));
    ASSERT_EQ(sizeof(double), sizeof(VxScalar));
    ASSERT_EQ(alignof(double), alignof(VxScalar));
#endif
    const XWORD saved = VxGetFPUControlWord();
    VxSetFPUControlWord(static_cast<XWORD>((saved & ~0x0f00) | 0x0300 | 0x003f));
    const VxScalarContext math;
    const VxScalar result = math.Load(16777217) + 0.25;
    EXPECT_EQ(16777217.25, result.ToDouble());
    EXPECT_EQ(16777218.0f, result.ToFloat());
    VxSetFPUControlWord(saved);
}
