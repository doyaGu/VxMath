#include "VxFPUControlWord.h"
#include "VxScalar.h"
#if VXMATH_ENABLE_X87_EMULATION
#include "VxFloat80.h"
#endif

#include <stdio.h>
#include <string.h>
#include <time.h>

#if VXMATH_ENABLE_X87_EMULATION
static float Step(VxFloatContext &math, float target, float current, float previous) {
    const VxFloat80 p = VxFloat80Load(math, current);
    const VxFloat80 error = VxFloat80Subtract(math, VxFloat80Load(math, target), p);
    const VxFloat80 delta = VxFloat80Subtract(math, p, VxFloat80Load(math, previous));
    const VxFloat80 force = VxFloat80Multiply(math, error, VxFloat80Load(math, 0.06f));
    const VxFloat80 pull = VxFloat80Multiply(math, force, VxFloat80Load(math, 0.016f));
    const VxFloat80 momentum = VxFloat80Multiply(math, delta, VxFloat80Load(math, 0.9f));
    return VxFloat80StoreFloat(math, VxFloat80Add(math, VxFloat80Add(math, pull, momentum), p));
}
#else
static float Step(double time, float target, float current, float previous) {
    const double p = current;
    volatile float result = (float)(((target - p) * 0.06f * time + (p - previous) * 0.9f) + p);
    return result;
}
#endif

static float Step(const VxScalarContext &math, float target, float current, float previous) {
    const VxScalar p = math.Load(current);
    return ((target - p) * 0.06f * 0.016f + (p - previous) * 0.9f + p).ToFloat();
}

enum { Steps = 32768 };

template <class T>
static double Measure(T &math, float *output, int repeats) {
    unsigned state = 1;
    float previous = 0.0f;
    float current = 0.0f;
    const clock_t begin = clock();
    for (int run = 0; run < repeats; ++run) {
        for (int i = 0; i < Steps; ++i) {
            state = state * 1664525u + 1013904223u;
            const float target = static_cast<int>(state >> 16) - 32768.0f;
            const float next = Step(math, target, current, previous);
            output[i] = next;
            previous = current;
            current = next;
        }
    }
    return (clock() - begin) * 1e9 / CLOCKS_PER_SEC / (Steps * repeats);
}

int main() {
    static float reference[Steps], expressions[Steps];
    const XWORD modes[] = {0x007f, 0x027f, 0x037f};
    const XWORD saved = VxGetFPUControlWord();
    int failures = 0;
    for (int i = 0; i < 3; ++i) {
        VxSetFPUControlWord(modes[i]);
        const int repeats = VXMATH_ENABLE_X87_EMULATION ? 24 : 256;
#if VXMATH_ENABLE_X87_EMULATION
        VxFloatContext baseline;
        VxFloatInitContext(baseline, modes[i]);
#else
        const double baseline = 0.016f;
#endif
        const VxScalarContext math;
        const double before = Measure(baseline, reference, repeats);
        const double after = Measure(math, expressions, repeats);
        const bool equal = memcmp(reference, expressions, sizeof(reference)) == 0;
        printf("cw=%04x reference=%.2f ns/step expression=%.2f ns/step equal=%d\n",
               static_cast<unsigned>(modes[i]), before, after, equal);
        if (!equal)
            ++failures;
    }
    VxSetFPUControlWord(saved);
    return failures;
}
