#include <cmath>
#include <cstdio>

float Estimate11(float value);
float Estimate17(float value);

int main() {
    // Read the constant table before the C++11 consumer has run any initializer.
    for (float x = 1; x <= 64; x += 0.25f) {
        const float first = Estimate17(x);
        const float second = Estimate11(x);
        const double root = std::sqrt(double(x));
        if (!(std::fabs(first * root - 1) <= 1.5 / 4096 &&
              std::fabs(second * root - 1) <= 1.5 / 4096)) {
            std::fprintf(stderr, "rsqrt(%g) returned %g and %g\n", x, first, second);
            return 1;
        }
    }
    return 0;
}
