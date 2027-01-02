#ifndef VXEIGENMATRIX_H
#define VXEIGENMATRIX_H

#include "VxMatrix.h"
#include <math.h>
#include <string.h>

// VxEigenMatrix class for computing eigenvalues/eigenvectors
class VxEigenMatrix : public VxMatrix {
public:
    VxEigenMatrix() = default;

    void Covariance(const float *points, XDWORD stride, XDWORD count) {
        // The original engine sets the x87 significand to 24 bits. Keep
        // the raw population moments in float, including the running sums.
        const unsigned char *cursor = reinterpret_cast<const unsigned char *>(points);
        float sx = 0, sy = 0, sz = 0;
        float xx = 0, yy = 0, zz = 0, xy = 0, xz = 0, yz = 0;
        for (XDWORD i = 0; i < count; ++i) {
            float point[3];
            memcpy(point, cursor, sizeof(point));
            const float x = point[0], y = point[1], z = point[2];
            sx += x;
            sy += y;
            sz += z;
            xx += x * x;
            yy += y * y;
            zz += z * z;
            xy += x * y;
            xz += x * z;
            yz += y * z;
            if (i + 1 < count) cursor += stride;
        }
        StoreCovariance(count, sx, sy, sz, xx, yy, zz, xy, xz, yz);
    }

#if defined(VX_SIMD_SSE)
    void CovarianceSIMD(const XBYTE *points, XDWORD stride, XDWORD count) {
        // Parallelize independent moments, never the reduction over points.
        __m128 sum = _mm_setzero_ps();
        __m128 squares = _mm_setzero_ps();
        __m128 products = _mm_setzero_ps();
        for (XDWORD i = 0; i < count; ++i) {
            float point[3];
            memcpy(point, points, sizeof(point));
            const __m128 xyz = VxSIMDLoadFloat3(point);
            const __m128 yzx = _mm_shuffle_ps(xyz, xyz, _MM_SHUFFLE(3, 0, 2, 1));
            sum = _mm_add_ps(sum, xyz);
            squares = _mm_add_ps(squares, _mm_mul_ps(xyz, xyz));
            products = _mm_add_ps(products, _mm_mul_ps(xyz, yzx));
            if (i + 1 < count) points += stride;
        }
        float s[4], q[4], p[4];
        _mm_storeu_ps(s, sum);
        _mm_storeu_ps(q, squares);
        _mm_storeu_ps(p, products);
        StoreCovariance(count, s[0], s[1], s[2], q[0], q[1], q[2], p[0], p[2], p[1]);
    }
#endif

private:
    void StoreCovariance(XDWORD count, float sx, float sy, float sz, float xx, float yy, float zz,
                         float xy, float xz, float yz) {
        const float inverse = 1.0f / count;
        const float mx = sx * inverse, my = sy * inverse, mz = sz * inverse;
        // For very large finite inputs the stored moment can overflow
        // before the register product of the means does.
        const auto covariance = [inverse](float sum, float a, float b) {
            if (sum == 0) return static_cast<float>(double(sum) - double(a) * b);
            if (isinf(sum) && isfinite(a) && isfinite(b)) return sum;
            return sum * inverse - a * b;
        };
        m_Data[0][0] = covariance(xx, mx, mx);
        m_Data[1][1] = covariance(yy, my, my);
        m_Data[2][2] = covariance(zz, mz, mz);
        m_Data[0][1] = m_Data[1][0] = covariance(xy, mx, my);
        m_Data[0][2] = m_Data[2][0] = covariance(xz, mx, mz);
        m_Data[1][2] = m_Data[2][1] = covariance(yz, my, mz);
        m_Data[0][3] = m_Data[1][3] = m_Data[2][3] = 0;
    }

public:
    void Tridiagonal(float *const diagonal, float *const offDiagonal) {
        const float a01 = m_Data[0][1], a02 = m_Data[0][2];
        const float a11 = m_Data[1][1], a12 = m_Data[1][2], a22 = m_Data[2][2];
        diagonal[0] = m_Data[0][0];
        offDiagonal[2] = 0;
        SetIdentity();
        if (!(fabsf(a02) >= FLT_EPSILON)) {
            diagonal[1] = a11;
            diagonal[2] = a22;
            offDiagonal[0] = a01;
            offDiagonal[1] = a12;
            return;
        }
        // A power of two keeps the squared terms within float range
        // without changing the significand or the absolute branch test.
        const float limit = 4.611686018e+18f; // 2^62
        const float scale = fabsf(a01) > limit || fabsf(a02) > limit ? 3.388131789e-21f : 1.0f; // 2^-68
        const float x = a01 * scale, y = a02 * scale;
        const float length = sqrtf(x * x + y * y);
        const float inverse = 1.0f / length;
        const float u = x * inverse, v = y * inverse;
        const float shift = (a22 * scale - a11 * scale) * v + 2 * (a12 * scale * u);
        diagonal[1] = (a11 * scale + shift * v) / scale;
        diagonal[2] = (a22 * scale - shift * v) / scale;
        offDiagonal[0] = length / scale;
        offDiagonal[1] = (a12 * scale - shift * u) / scale;
        m_Data[1][1] = u;
        m_Data[1][2] = m_Data[2][1] = v;
        m_Data[2][2] = -u;
    }

private:
    // The x87 register exponent extends beyond float. Shift only the
    // register quantities for subnormal or near-overflow matrices, while
    // retaining the original float stores in the QL iteration.
    template<int Shift>
    XBOOL QLIterations(float *d, float *e) {
        constexpr float factor = 1.844674407e+19f; // 2^64
        constexpr float scale = Shift == 0 ? 1.0f : (Shift > 0 ? factor : 1.0f / factor);
        constexpr float store = 1.0f / scale;
        for (int i = 0; i < 2; ++i) {
            int iteration = 0;
            for (; iteration < 32; ++iteration) {
                int m = i;
                while (m < 2) {
                    const float sum = fabsf(d[m]) * scale + fabsf(d[m + 1]) * scale;
                    if (fabsf(e[m]) * scale + sum == sum) break;
                    ++m;
                }
                if (m == i) break;
                const float shift = (d[i + 1] * scale - d[i] * scale) / (2 * (e[i] * scale));
                const float radius = sqrtf(shift * shift + 1);
                float g = e[i] * scale / (shift >= 0 ? shift + radius : shift - radius) + (d[m] * scale - d[i] * scale);
                float sine = 1, cosine = 1, correction = 0;
                for (int j = m - 1; j >= i; --j) {
                    const float f = (sine * e[j]) * scale, b = (cosine * e[j]) * scale;
                    if (fabsf(g) > fabsf(f)) {
                        const float ratio = f / g, norm = sqrtf(ratio * ratio + 1);
                        e[j + 1] = norm * g * store;
                        cosine = 1 / norm;
                        sine = ratio * cosine;
                    } else {
                        const float ratio = g / f, norm = sqrtf(ratio * ratio + 1);
                        e[j + 1] = f * norm * store;
                        sine = 1 / norm;
                        cosine = ratio * sine;
                    }
                    const float old = d[j + 1] * scale - correction * scale;
                    const float rotated = ((d[j] * scale - old) * sine + 2 * (b * cosine)) * store;
                    const float delta = sine * (rotated * scale);
                    correction = delta * store;
                    d[j + 1] = (old + delta) * store;
                    g = cosine * (rotated * scale) - b;
                    for (int row = 0; row < 3; ++row) {
                        const float next = m_Data[row][j + 1], previous = m_Data[row][j];
                        m_Data[row][j + 1] = cosine * next + sine * previous;
                        m_Data[row][j] = cosine * previous - sine * next;
                    }
                }
                d[i] -= correction;
                e[i] = g * store;
                e[m] = 0;
            }
            if (iteration == 32) return FALSE;
        }
        return TRUE;
    }

public:
    XBOOL QLAlgorithm(float *d, float *e) {
        const float maximum = fmaxf(fmaxf(fabsf(d[0]), fabsf(d[1])),
                                    fmaxf(fabsf(d[2]), fmaxf(fabsf(e[0]), fabsf(e[1]))));
        if (maximum > 2.126764793e+37f /* 2^124 */) return QLIterations<-64>(d, e);
        if (maximum < 7.888609052e-31f /* 2^-100 */ && maximum > 0) return QLIterations<64>(d, e);
        return QLIterations<0>(d, e);
    }

    void EigenStuff3() {
        float diagonal[3];
        float offDiagonal[3];
        Tridiagonal(diagonal, offDiagonal);
        QLAlgorithm(diagonal, offDiagonal);
    }
};

#endif // VXEIGENMATRIX_H
