#include "VxBbox.h"
#include "VxMatrix.h"

void Vx3DRotateVector(VxVector *ResultVector, const VxMatrix &Mat, const VxVector *Vector) {
#if defined(VX_SIMD_SSE)
    VxSIMDRotateVectorM(ResultVector, &Mat, Vector);
#else
    const double vx = Vector->x, vy = Vector->y, vz = Vector->z;
    VxVector temp;
    for (int c = 0; c < 3; ++c) {
        const double x = vx * Mat[0][c], y = vy * Mat[1][c], z = vz * Mat[2][c];
        temp[c] = static_cast<float>(x + y + z);
    }
    *ResultVector = temp;
#endif
}

void Vx3DMultiplyMatrixVector(VxVector *ResultVector, const VxMatrix &Mat, const VxVector *Vector) {
#if defined(VX_SIMD_SSE)
    VxSIMDMultiplyMatrixVector(ResultVector, &Mat, Vector);
#else
    const double vx = Vector->x, vy = Vector->y, vz = Vector->z;
    VxVector temp;
    for (int c = 0; c < 3; ++c) {
        const double x = vx * Mat[0][c], y = vy * Mat[1][c], z = vz * Mat[2][c], translation = Mat[3][c];
        temp[c] = static_cast<float>(x + y + z + translation);
    }
    *ResultVector = temp;
#endif
}

void Vx3DMultiplyMatrix(VxMatrix &ResultMat, const VxMatrix &MatA, const VxMatrix &MatB) {
#if defined(VX_SIMD_SSE)
    VxSIMDMultiplyMatrixM(&ResultMat, &MatA, &MatB);
#else
    VxMatrix temp;
    for (int i = 0; i < 4; i++) {
        const double bi0 = MatB[i][0], bi1 = MatB[i][1], bi2 = MatB[i][2];
        for (int j = 0; j < 3; j++)
            temp[i][j] = VxMatrixAffineSum(double(MatA[0][j]) * bi0,
                double(MatA[1][j]) * bi1, double(MatA[2][j]) * bi2, i == 3 ? MatA[3][j] : 0.0);
    }
    temp[0][3] = 0.0f; temp[1][3] = 0.0f; temp[2][3] = 0.0f; temp[3][3] = 1.0f;
    ResultMat = temp;
#endif
}

// On a NaN result, identify the first unordered product in each pair
// before selecting between the high and low pairs (ADDPS high, low).
static inline float VxMatrixPair(float x, float y, float a, float b) {
    const float first = x * a, second = y * b;
    if (first != first)
        return VxPackedNaN(x, a);
    if (second != second)
        return VxPackedNaN(y, b);
    const float sum = first + second;
    return sum == sum ? sum : VxPackedNaN(first, second);
}

static inline float VxMatrixProductNaN(const VxMatrix &a, const VxMatrix &b, int row, int col) {
    const float hi = VxMatrixPair(b[row][2], b[row][3], a[2][col], a[3][col]);
    const float lo = VxMatrixPair(b[row][0], b[row][1], a[0][col], a[1][col]);
    return VxPackedNaN(hi, lo);
}

static inline void VxMatrixProductNative(VxMatrix &ResultMat, const VxMatrix &MatA, const VxMatrix &MatB) {
    VxMatrix temp;
    for (int i = 0; i < 4; i++) {
        const float bi0 = MatB[i][0], bi1 = MatB[i][1], bi2 = MatB[i][2], bi3 = MatB[i][3];
        for (int j = 0; j < 4; j++) {
            // The original adds pairs, each step a float.
            const float value = (bi2 * MatA[2][j] + bi3 * MatA[3][j]) + (bi0 * MatA[0][j] + bi1 * MatA[1][j]);
            temp[i][j] = value == value ? value : VxMatrixProductNaN(MatA, MatB, i, j);
        }
    }
    ResultMat = temp;
}

void Vx3DMultiplyMatrix4(VxMatrix &ResultMat, const VxMatrix &MatA, const VxMatrix &MatB) {
#if defined(VX_SIMD_SSE)
    if (VxSIMDMatrixProduct<true>(ResultMat, MatA, MatB))
        return;
#endif
    VxMatrixProductNative(ResultMat, MatA, MatB);
}

void Vx3DInverseMatrix(VxMatrix &InverseMat, const VxMatrix &Mat) {
#if defined(VX_SIMD_SSE)
    VxSIMDInverseAffineMatrix(&InverseMat, &Mat);
#else
    const double determinant = VxMatrixInverseDeterminant(Mat);
    if (determinant == 0.0) {
        return;
    }
    double linear[3][3];
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            const int i = (column + 1) % 3, j = (column + 2) % 3;
            const int k = (row + 1) % 3, l = (row + 2) % 3;
            linear[row][column] = (double(Mat[i][k]) * Mat[j][l] - double(Mat[i][l]) * Mat[j][k]) / determinant;
        }
    }

    VxMatrix temp;
    temp.SetIdentity();
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 3; ++row) {
            temp[row][column] = static_cast<float>(linear[row][column]);
        }
        const double translation = Mat[3][0] * linear[0][column]
                                 + Mat[3][1] * linear[1][column]
                                 + Mat[3][2] * linear[2][column];
        temp[3][column] = static_cast<float>(-translation);
    }
    InverseMat = temp;
#endif
}

template <bool translate, int columns>
static void VxTransformBatch(char *dst, const VxMatrix &m, const char *src, int count,
                             ptrdiff_t dstStride, ptrdiff_t srcStride) {
    if (count <= 0) return;
    // Snapshot the matrix before writing any potentially overlapping output.
#if defined(VX_SIMD_SSE)
    __m128d rows[translate ? 4 : 3][2];
    for (int r = 0; r < (translate ? 4 : 3); ++r) {
        const __m128 row = _mm_loadu_ps(m[r]);
        rows[r][0] = _mm_cvtps_pd(row);
        rows[r][1] = columns == 4 ? _mm_cvtps_pd(_mm_movehl_ps(row, row)) : _mm_set_pd(0.0, m[r][2]);
    }
#else
    double rows[translate ? 4 : 3][columns];
    for (int r = 0; r < (translate ? 4 : 3); ++r)
        for (int c = 0; c < columns; ++c)
            rows[r][c] = m[r][c];
#endif
    for (;;) {
        const VxVector &v = *reinterpret_cast<const VxVector *>(src);
#if defined(VX_SIMD_SSE)
        const __m128d vx = _mm_set1_pd(v.x), vy = _mm_set1_pd(v.y), vz = _mm_set1_pd(v.z);
        __m128 parts[2];
        for (int half = 0; half < 2; ++half) {
            const __m128d x = _mm_mul_pd(rows[0][half], vx);
            const __m128d y = _mm_mul_pd(rows[1][half], vy);
            const __m128d z = _mm_mul_pd(rows[2][half], vz);
            const __m128d sum = _mm_add_pd(_mm_add_pd(x, y), z);
            parts[half] = _mm_cvtpd_ps(translate ? _mm_add_pd(sum, rows[3][half]) : sum);
        }
        const __m128 result = _mm_movelh_ps(parts[0], parts[1]);
        if (columns == 4)
            VxSIMDStoreFloat4(reinterpret_cast<float *>(dst), result);
        else
            VxSIMDStoreFloat3(reinterpret_cast<float *>(dst), result);
#else
        float result[columns];
        for (int c = 0; c < columns; ++c) {
            const double sum = v.x * rows[0][c] + v.y * rows[1][c] + v.z * rows[2][c];
            result[c] = static_cast<float>(translate ? sum + rows[3][c] : sum);
        }
        memcpy(dst, result, sizeof(result));
#endif
        if (--count == 0) return;
        src += srcStride;
        dst += dstStride;
    }
}

void Vx3DMultiplyMatrixVectorMany(VxVector *out, const VxMatrix &m, const VxVector *in, int count, int stride) {
    VxTransformBatch<true, 3>(reinterpret_cast<char *>(out), m, reinterpret_cast<const char *>(in),
                              count, stride, stride);
}

void Vx3DRotateVectorMany(VxVector *out, const VxMatrix &m, const VxVector *in, int count, int stride) {
    VxTransformBatch<false, 3>(reinterpret_cast<char *>(out), m, reinterpret_cast<const char *>(in),
                               count, stride, stride);
}

void Vx3DMultiplyMatrixVectorStrided(VxStridedData *dst, VxStridedData *src, const VxMatrix &m, int count) {
    if (count <= 0 || !dst || !src || !dst->Ptr || !src->Ptr) return;
    VxTransformBatch<true, 3>(static_cast<char *>(dst->Ptr), m, static_cast<const char *>(src->Ptr),
                              count, dst->Stride, src->Stride);
}

void Vx3DMultiplyMatrixVector4Strided(VxStridedData *dst, VxStridedData *src, const VxMatrix &m, int count) {
    if (count <= 0 || !dst || !src || !dst->Ptr || !src->Ptr) return;
    VxTransformBatch<true, 4>(static_cast<char *>(dst->Ptr), m, static_cast<const char *>(src->Ptr),
                              count, dst->Stride, src->Stride);
}

void Vx3DRotateVectorStrided(VxStridedData *dst, VxStridedData *src, const VxMatrix &m, int count) {
    if (count <= 0 || !dst || !src || !dst->Ptr || !src->Ptr) return;
    VxTransformBatch<false, 3>(static_cast<char *>(dst->Ptr), m, static_cast<const char *>(src->Ptr),
                               count, dst->Stride, src->Stride);
}

void Vx3DMatrixFromRotation(VxMatrix &ResultMat, const VxVector &Vector, float Angle) {
    float c, s;
    VxRotationSinCos(Angle, s, c);
    const float t = 1.0f - c;
    VxVector axis = Vector;
    VxNormalizeRotationAxis(axis);
    const float x = axis.x, y = axis.y, z = axis.z;
    const float xx=x*x, yy=y*y, zz=z*z;
    const float xy=x*y, xz=x*z, yz=y*z;
    const float xs=x*s, ys=y*s, zs=z*s;
    const float xyt=xy*t, xzt=xz*t, yzt=yz*t;
    ResultMat[0][0] = (1.0f-xx)*c+xx; ResultMat[0][1] = xyt-zs; ResultMat[0][2] = xzt+ys; ResultMat[0][3] = 0.0f;
    ResultMat[1][0] = xyt+zs; ResultMat[1][1] = (1.0f-yy)*c+yy; ResultMat[1][2] = yzt-xs; ResultMat[1][3] = 0.0f;
    ResultMat[2][0] = xzt-ys; ResultMat[2][1] = yzt+xs; ResultMat[2][2] = (1.0f-zz)*c+zz; ResultMat[2][3] = 0.0f;
    ResultMat[3][0] = 0.0f;    ResultMat[3][1] = 0.0f;    ResultMat[3][2] = 0.0f;    ResultMat[3][3] = 1.0f;
}

void Vx3DMatrixFromEulerAngles(VxMatrix &Mat, float eax, float eay, float eaz) {
    float cx, sx, cy, sy, cz, sz;
    if (fabsf(eax) <= 1e-8f) { cx = 1.0f; sx = 0.0f; } else { VxRotationSinCos(eax, sx, cx); }
    if (fabsf(eay) <= 1e-8f) { cy = 1.0f; sy = 0.0f; } else { VxRotationSinCos(eay, sy, cy); }
    if (fabsf(eaz) <= 1e-8f) { cz = 1.0f; sz = 0.0f; } else { VxRotationSinCos(eaz, sz, cz); }
    // 0x2429B280 stores the x/z products before multiplying by sin(y).
    // Reassociation changes overflow and zero products for large angles.
    const float cxcz=cx*cz, cxsz=cx*sz, sxcz=sx*cz, sxsz=sx*sz;
    Mat[0][0] = cz*cy;            Mat[0][1] = sz*cy;            Mat[0][2] = -sy;    Mat[0][3] = 0.0f;
    Mat[1][0] = sxcz*sy - cxsz;   Mat[1][1] = sxsz*sy + cxcz;   Mat[1][2] = sx*cy;  Mat[1][3] = 0.0f;
    Mat[2][0] = cxcz*sy + sxsz;   Mat[2][1] = cxsz*sy - sxcz;   Mat[2][2] = cx*cy;  Mat[2][3] = 0.0f;
    Mat[3][0] = 0.0f;              Mat[3][1] = 0.0f;              Mat[3][2] = 0.0f;   Mat[3][3] = 1.0f;
}

// The native point transform accumulates in double. If it produced a
// NaN, recover the first unordered operation before adding the edges.
static inline float VxBoxOriginNaN(const VxVector &v, const VxMatrix &m, int column) {
    double sum = 0;
    for (int i = 0; i < 3; ++i) {
        const double product = double(m[i][column]) * v[i];
        if (product != product)
            return VxPackedNaN(m[i][column], v[i]);
        sum += product;
        if (sum != sum)
            return VxPackedNaN(0, 0);
    }
    return VxPackedNaN(m[3][column], 0);
}

static inline void VxBoxCornersNative(VxVector *pts, const VxBbox &box, const VxMatrix &m) {
    for (int i = 0; i < 3; ++i)
        if (pts[0][i] != pts[0][i])
            pts[0][i] = VxBoxOriginNaN(box.Min, m, i);
    const VxVector size = box.Max - box.Min;
    const VxVector xVec = VxVector(size.x) * VxVector(m[0][0], m[0][1], m[0][2]);
    const VxVector yVec = VxVector(size.y) * VxVector(m[1][0], m[1][1], m[1][2]);
    const VxVector zVec = VxVector(size.z) * VxVector(m[2][0], m[2][1], m[2][2]);
    pts[1] = pts[0] + zVec;
    pts[2] = pts[0] + yVec;
    pts[3] = pts[1] + yVec;
    pts[4] = pts[0] + xVec;
    pts[5] = pts[4] + zVec;
    pts[6] = pts[4] + yVec;
    pts[7] = pts[5] + yVec;
}

void VxBbox::TransformTo(VxVector *pts, const VxMatrix &Mat) const {
#if defined(VX_SIMD_SSE)
    VxVector origin;
    Vx3DMultiplyMatrixVector(&origin, Mat, &Min);
    const __m128 base = VxSIMDLoadFloat3(&origin.x);
    const __m128 size = _mm_sub_ps(VxSIMDLoadFloat3(&Max.x), VxSIMDLoadFloat3(&Min.x));
    const __m128 x = _mm_mul_ps(_mm_loadu_ps(Mat[0]), _mm_shuffle_ps(size, size, 0));
    const __m128 y = _mm_mul_ps(_mm_loadu_ps(Mat[1]), _mm_shuffle_ps(size, size, 0x55));
    const __m128 z = _mm_mul_ps(_mm_loadu_ps(Mat[2]), _mm_shuffle_ps(size, size, 0xaa));
    const __m128 first = VxBoxFace(pts, base, y, z);
    const __m128 last = VxBoxFace(pts + 4, _mm_add_ps(base, x), y, z);
    // A NaN at any corner also reaches its face's diagonal.
    if (_mm_movemask_ps(_mm_cmpunord_ps(first, last)) & 7)
        VxBoxCornersNative(pts, *this, Mat);
#else
    Vx3DMultiplyMatrixVector(&pts[0], Mat, &Min);
    VxBoxCornersNative(pts, *this, Mat);
#endif
}
