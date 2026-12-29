// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include <array>

namespace l001 {

inline constexpr auto kL001TensorRuntimeC17Parts = std::to_array<const char*>({
R"C(
#if defined(L001_TENSOR_BACKEND_BLAS)
#include <cblas.h>
#endif
#if defined(L001_TENSOR_BACKEND_SIMD) && defined(__AVX2__) && defined(__FMA__)
#include <immintrin.h>
#endif
enum {
    L001_TENSOR_DTYPE_F64 = 0,
    L001_TENSOR_DTYPE_F32 = 1
};
enum {
    L001_TENSOR_DEV_CPU = 0,
    L001_TENSOR_DEV_GPU = 1
};
enum {
    L001_TENSOR_ERR_SHAPE_MISMATCH = 0,
    L001_TENSOR_ERR_DTYPE_MISMATCH = 1,
    L001_TENSOR_ERR_INVALID_SHAPE = 2,
    L001_TENSOR_ERR_INVALID_OP = 3,
    L001_TENSOR_ERR_OOM = 4,
    L001_TENSOR_ERR_NO_GRAD = 5,
    L001_TENSOR_ERR_DEVICE_UNAVAILABLE = 6,
    L001_TENSOR_ERR_DEVICE_MISMATCH = 7,
    L001_TENSOR_ERR_DEVICE_EXEC_FAILED = 8
};
enum {
    L001_TOP_LEAF = 0,
    L001_TOP_ADD = 1,
    L001_TOP_SUB = 2,
    L001_TOP_MUL = 3,
    L001_TOP_MATMUL = 4,
    L001_TOP_ADD_BIAS = 5,
    L001_TOP_SCALE = 6,
    L001_TOP_TANH = 7,
    L001_TOP_RELU = 8,
    L001_TOP_SUM = 9,
    L001_TOP_MEAN = 10,
    L001_TOP_MSE_LOSS = 11,
    L001_TOP_SOFTMAX_CE_LOSS = 12,
    L001_TOP_TRANSPOSE = 13,
    L001_TOP_SOFTMAX = 14,
    L001_TOP_GELU = 15,
    L001_TOP_LAYER_NORM = 16,
    L001_TOP_EMBEDDING = 17,
    L001_TOP_RESHAPE = 18,
    L001_TOP_SLICE_COLS = 19,
    L001_TOP_CONCAT_COLS = 20
};

typedef struct l001_tensor_node l001_tensor_node;
struct l001_tensor_node {
    uint64_t refs;
    /* Optimizers mutate leaf data. Each forward edge records the version it read. */
    uint64_t data_version;
    uint64_t lhs_version, rhs_version, aux_version;
    uint8_t dtype;
    uint8_t requires_grad;
    uint8_t op;
    uint8_t device_kind;
    uint32_t device_index;
    size_t rows;
    size_t cols;
    size_t count;
    double *data_f64;
    double *grad_f64;
    float *data_f32;
    float *grad_f32;
    uint64_t device_data;
    uint64_t device_grad;
    uint64_t device_indices;
    l001_tensor_node *lhs;
    l001_tensor_node *rhs;
    l001_tensor_node *aux;
    size_t *indices;
    size_t slice_start;
    double scalar_arg;
};

typedef struct {
    l001_tensor_node *node;
} l001_tensor;
_Static_assert(sizeof(l001_tensor) == 8 && _Alignof(l001_tensor) == 8, "L001 Tensor layout mismatch");

typedef struct {
    const char *name;
    void (*matmul_f64)(size_t M, size_t K, size_t N, const double *a, const double *b, double *c);
    void (*matmul_f32)(size_t M, size_t K, size_t N, const float *a, const float *b, float *c);
    void (*matmul_grad_a_f64)(size_t M, size_t K, size_t N, const double *dout, const double *b, double *da);
    void (*matmul_grad_b_f64)(size_t M, size_t K, size_t N, const double *a, const double *dout, double *db);
    void (*matmul_grad_a_f32)(size_t M, size_t K, size_t N, const float *dout, const float *b, float *da);
    void (*matmul_grad_b_f32)(size_t M, size_t K, size_t N, const float *a, const float *dout, float *db);
} l001_tensor_ops;

static void l001_tensor_cpu_matmul_f64(size_t M, size_t K, size_t N, const double *a, const double *b, double *c) {
    for (size_t m = 0; m < M; ++m)
        for (size_t k = 0; k < K; ++k) {
            double av = a[m * K + k];
            for (size_t n = 0; n < N; ++n) c[m * N + n] += av * b[k * N + n];
        }
}

static void l001_tensor_cpu_matmul_f32(size_t M, size_t K, size_t N, const float *a, const float *b, float *c) {
    for (size_t m = 0; m < M; ++m)
        for (size_t k = 0; k < K; ++k) {
            float av = a[m * K + k];
            for (size_t n = 0; n < N; ++n) c[m * N + n] += av * b[k * N + n];
        }
}

static void l001_tensor_cpu_matmul_grad_a_f64(size_t M, size_t K, size_t N, const double *dout, const double *b, double *da) {
    for (size_t m = 0; m < M; ++m)
        for (size_t k = 0; k < K; ++k) {
            double sum = 0.0;
            for (size_t j = 0; j < N; ++j) sum += dout[m * N + j] * b[k * N + j];
            da[m * K + k] += sum;
        }
}

static void l001_tensor_cpu_matmul_grad_b_f64(size_t M, size_t K, size_t N, const double *a, const double *dout, double *db) {
    for (size_t m = 0; m < M; ++m)
        for (size_t k = 0; k < K; ++k) {
            double av = a[m * K + k];
            for (size_t j = 0; j < N; ++j) db[k * N + j] += av * dout[m * N + j];
        }
}

static void l001_tensor_cpu_matmul_grad_a_f32(size_t M, size_t K, size_t N, const float *dout, const float *b, float *da) {
    for (size_t m = 0; m < M; ++m)
        for (size_t k = 0; k < K; ++k) {
            float sum = 0.0f;
            for (size_t j = 0; j < N; ++j) sum += dout[m * N + j] * b[k * N + j];
            da[m * K + k] += sum;
        }
}

static void l001_tensor_cpu_matmul_grad_b_f32(size_t M, size_t K, size_t N, const float *a, const float *dout, float *db) {
    for (size_t m = 0; m < M; ++m)
        for (size_t k = 0; k < K; ++k) {
            float av = a[m * K + k];
            for (size_t j = 0; j < N; ++j) db[k * N + j] += av * dout[m * N + j];
        }
}

#if defined(L001_TENSOR_BACKEND_SIMD)
static void l001_tensor_simd_axpy_f64(size_t len, double alpha, const double * restrict x, double * restrict y) {
    size_t i = 0;
#if defined(__AVX2__) && defined(__FMA__)
    __m256d va = _mm256_set1_pd(alpha);
    for (; i + 4 <= len; i += 4) {
        __m256d vx = _mm256_loadu_pd(x + i);
        __m256d vy = _mm256_loadu_pd(y + i);
        _mm256_storeu_pd(y + i, _mm256_fmadd_pd(va, vx, vy));
    }
#endif
    for (; i < len; ++i) y[i] += alpha * x[i];
}

static void l001_tensor_simd_axpy_f32(size_t len, float alpha, const float * restrict x, float * restrict y) {
    size_t i = 0;
#if defined(__AVX2__) && defined(__FMA__)
    __m256 va = _mm256_set1_ps(alpha);
    for (; i + 8 <= len; i += 8) {
        __m256 vx = _mm256_loadu_ps(x + i);
        __m256 vy = _mm256_loadu_ps(y + i);
        _mm256_storeu_ps(y + i, _mm256_fmadd_ps(va, vx, vy));
    }
#endif
    for (; i < len; ++i) y[i] += alpha * x[i];
}

static double l001_tensor_simd_dot_f64(size_t len, const double * restrict a, const double * restrict b) {
    size_t i = 0;
    double sum = 0.0;
#if defined(__AVX2__) && defined(__FMA__)
    __m256d acc = _mm256_setzero_pd();
    for (; i + 4 <= len; i += 4)
        acc = _mm256_fmadd_pd(_mm256_loadu_pd(a + i), _mm256_loadu_pd(b + i), acc);
    double lanes[4];
    _mm256_storeu_pd(lanes, acc);
    sum = (lanes[0] + lanes[1]) + (lanes[2] + lanes[3]);
#else
    double s0 = 0.0, s1 = 0.0, s2 = 0.0, s3 = 0.0;
    for (; i + 4 <= len; i += 4) {
        s0 += a[i] * b[i];
        s1 += a[i + 1] * b[i + 1];
        s2 += a[i + 2] * b[i + 2];
        s3 += a[i + 3] * b[i + 3];
    }
    sum = (s0 + s1) + (s2 + s3);
#endif
    for (; i < len; ++i) sum += a[i] * b[i];
    return sum;
}

static float l001_tensor_simd_dot_f32(size_t len, const float * restrict a, const float * restrict b) {
    size_t i = 0;
    float sum = 0.0f;
#if defined(__AVX2__) && defined(__FMA__)
    __m256 acc = _mm256_setzero_ps();
    for (; i + 8 <= len; i += 8)
        acc = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), acc);
    float lanes[8];
    _mm256_storeu_ps(lanes, acc);
    sum = ((lanes[0] + lanes[1]) + (lanes[2] + lanes[3])) +
          ((lanes[4] + lanes[5]) + (lanes[6] + lanes[7]));
#else
    float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f, s3 = 0.0f;
    for (; i + 4 <= len; i += 4) {
        s0 += a[i] * b[i];
        s1 += a[i + 1] * b[i + 1];
        s2 += a[i + 2] * b[i + 2];
        s3 += a[i + 3] * b[i + 3];
    }
    sum = (s0 + s1) + (s2 + s3);
#endif
    for (; i < len; ++i) sum += a[i] * b[i];
    return sum;
}

static void l001_tensor_simd_matmul_f64(size_t M, size_t K, size_t N, const double *a, const double *b, double *c) {
    const size_t BM = 32, BK = 32, BN = 64;
    for (size_t m0 = 0; m0 < M; m0 += BM) {
        size_t m1 = (m0 + BM < M) ? (m0 + BM) : M;
        for (size_t k0 = 0; k0 < K; k0 += BK) {
            size_t k1 = (k0 + BK < K) ? (k0 + BK) : K;
            for (size_t n0 = 0; n0 < N; n0 += BN) {
                size_t nlen = (n0 + BN < N) ? BN : (N - n0);
                for (size_t m = m0; m < m1; ++m) {
                    double *crow = c + m * N + n0;
                    for (size_t k = k0; k < k1; ++k)
                        l001_tensor_simd_axpy_f64(nlen, a[m * K + k], b + k * N + n0, crow);
                }
            }
        }
    }
}

static void l001_tensor_simd_matmul_f32(size_t M, size_t K, size_t N, const float *a, const float *b, float *c) {
    const size_t BM = 32, BK = 32, BN = 64;
    for (size_t m0 = 0; m0 < M; m0 += BM) {
        size_t m1 = (m0 + BM < M) ? (m0 + BM) : M;
        for (size_t k0 = 0; k0 < K; k0 += BK) {
            size_t k1 = (k0 + BK < K) ? (k0 + BK) : K;
            for (size_t n0 = 0; n0 < N; n0 += BN) {
                size_t nlen = (n0 + BN < N) ? BN : (N - n0);
                for (size_t m = m0; m < m1; ++m) {
                    float *crow = c + m * N + n0;
                    for (size_t k = k0; k < k1; ++k)
                        l001_tensor_simd_axpy_f32(nlen, a[m * K + k], b + k * N + n0, crow);
                }
            }
        }
    }
}

static void l001_tensor_simd_matmul_grad_a_f64(size_t M, size_t K, size_t N, const double *dout, const double *b, double *da) {
    for (size_t m = 0; m < M; ++m) {
        const double *drow = dout + m * N;
        double *arow = da + m * K;
        for (size_t k = 0; k < K; ++k)
            arow[k] += l001_tensor_simd_dot_f64(N, drow, b + k * N);
    }
}

static void l001_tensor_simd_matmul_grad_b_f64(size_t M, size_t K, size_t N, const double *a, const double *dout, double *db) {
    const size_t BM = 32, BK = 32, BN = 64;
    for (size_t m0 = 0; m0 < M; m0 += BM) {
        size_t m1 = (m0 + BM < M) ? (m0 + BM) : M;
        for (size_t k0 = 0; k0 < K; k0 += BK) {
            size_t k1 = (k0 + BK < K) ? (k0 + BK) : K;
            for (size_t n0 = 0; n0 < N; n0 += BN) {
                size_t nlen = (n0 + BN < N) ? BN : (N - n0);
                for (size_t m = m0; m < m1; ++m) {
                    const double *drow = dout + m * N + n0;
                    for (size_t k = k0; k < k1; ++k)
                        l001_tensor_simd_axpy_f64(nlen, a[m * K + k], drow, db + k * N + n0);
                }
            }
        }
    }
}

static void l001_tensor_simd_matmul_grad_a_f32(size_t M, size_t K, size_t N, const float *dout, const float *b, float *da) {
    for (size_t m = 0; m < M; ++m) {
        const float *drow = dout + m * N;
        float *arow = da + m * K;
        for (size_t k = 0; k < K; ++k)
            arow[k] += l001_tensor_simd_dot_f32(N, drow, b + k * N);
    }
)C",
R"C(}

static void l001_tensor_simd_matmul_grad_b_f32(size_t M, size_t K, size_t N, const float *a, const float *dout, float *db) {
    const size_t BM = 32, BK = 32, BN = 64;
    for (size_t m0 = 0; m0 < M; m0 += BM) {
        size_t m1 = (m0 + BM < M) ? (m0 + BM) : M;
        for (size_t k0 = 0; k0 < K; k0 += BK) {
            size_t k1 = (k0 + BK < K) ? (k0 + BK) : K;
            for (size_t n0 = 0; n0 < N; n0 += BN) {
                size_t nlen = (n0 + BN < N) ? BN : (N - n0);
                for (size_t m = m0; m < m1; ++m) {
                    const float *drow = dout + m * N + n0;
                    for (size_t k = k0; k < k1; ++k)
                        l001_tensor_simd_axpy_f32(nlen, a[m * K + k], drow, db + k * N + n0);
                }
            }
        }
    }
}
#endif

#if defined(L001_TENSOR_BACKEND_BLAS)
static void l001_tensor_blas_matmul_f64(size_t M, size_t K, size_t N, const double *a, const double *b, double *c) {
    if (M > (size_t)INT_MAX || K > (size_t)INT_MAX || N > (size_t)INT_MAX) {
        l001_tensor_cpu_matmul_f64(M, K, N, a, b, c); return;
    }
    cblas_dgemm(CblasRowMajor, CblasNoTrans, CblasNoTrans,
                (int)M, (int)N, (int)K, 1.0, a, (int)K, b, (int)N, 1.0, c, (int)N);
}
static void l001_tensor_blas_matmul_f32(size_t M, size_t K, size_t N, const float *a, const float *b, float *c) {
    if (M > (size_t)INT_MAX || K > (size_t)INT_MAX || N > (size_t)INT_MAX) {
        l001_tensor_cpu_matmul_f32(M, K, N, a, b, c); return;
    }
    cblas_sgemm(CblasRowMajor, CblasNoTrans, CblasNoTrans,
                (int)M, (int)N, (int)K, 1.0f, a, (int)K, b, (int)N, 1.0f, c, (int)N);
}
static void l001_tensor_blas_matmul_grad_a_f64(size_t M, size_t K, size_t N, const double *dout, const double *b, double *da) {
    if (M > (size_t)INT_MAX || K > (size_t)INT_MAX || N > (size_t)INT_MAX) {
        l001_tensor_cpu_matmul_grad_a_f64(M, K, N, dout, b, da); return;
    }
    cblas_dgemm(CblasRowMajor, CblasNoTrans, CblasTrans,
                (int)M, (int)K, (int)N, 1.0, dout, (int)N, b, (int)N, 1.0, da, (int)K);
}
static void l001_tensor_blas_matmul_grad_b_f64(size_t M, size_t K, size_t N, const double *a, const double *dout, double *db) {
    if (M > (size_t)INT_MAX || K > (size_t)INT_MAX || N > (size_t)INT_MAX) {
        l001_tensor_cpu_matmul_grad_b_f64(M, K, N, a, dout, db); return;
    }
    cblas_dgemm(CblasRowMajor, CblasTrans, CblasNoTrans,
                (int)K, (int)N, (int)M, 1.0, a, (int)K, dout, (int)N, 1.0, db, (int)N);
}
static void l001_tensor_blas_matmul_grad_a_f32(size_t M, size_t K, size_t N, const float *dout, const float *b, float *da) {
    if (M > (size_t)INT_MAX || K > (size_t)INT_MAX || N > (size_t)INT_MAX) {
        l001_tensor_cpu_matmul_grad_a_f32(M, K, N, dout, b, da); return;
    }
    cblas_sgemm(CblasRowMajor, CblasNoTrans, CblasTrans,
                (int)M, (int)K, (int)N, 1.0f, dout, (int)N, b, (int)N, 1.0f, da, (int)K);
}
static void l001_tensor_blas_matmul_grad_b_f32(size_t M, size_t K, size_t N, const float *a, const float *dout, float *db) {
    if (M > (size_t)INT_MAX || K > (size_t)INT_MAX || N > (size_t)INT_MAX) {
        l001_tensor_cpu_matmul_grad_b_f32(M, K, N, a, dout, db); return;
    }
    cblas_sgemm(CblasRowMajor, CblasTrans, CblasNoTrans,
                (int)K, (int)N, (int)M, 1.0f, a, (int)K, dout, (int)N, 1.0f, db, (int)N);
}
#endif

static const l001_tensor_ops *l001_tensor_backend_ops(void) {
#if defined(L001_TENSOR_BACKEND_BLAS)
    static const l001_tensor_ops ops = {
        "blas",
        l001_tensor_blas_matmul_f64, l001_tensor_blas_matmul_f32,
        l001_tensor_blas_matmul_grad_a_f64, l001_tensor_blas_matmul_grad_b_f64,
        l001_tensor_blas_matmul_grad_a_f32, l001_tensor_blas_matmul_grad_b_f32
    };
#elif defined(L001_TENSOR_BACKEND_SIMD)
    static const l001_tensor_ops ops = {
        "simd",
        l001_tensor_simd_matmul_f64, l001_tensor_simd_matmul_f32,
        l001_tensor_simd_matmul_grad_a_f64, l001_tensor_simd_matmul_grad_b_f64,
        l001_tensor_simd_matmul_grad_a_f32, l001_tensor_simd_matmul_grad_b_f32
    };
#else
    static const l001_tensor_ops ops = {
        "cpu",
        l001_tensor_cpu_matmul_f64, l001_tensor_cpu_matmul_f32,
        l001_tensor_cpu_matmul_grad_a_f64, l001_tensor_cpu_matmul_grad_b_f64,
        l001_tensor_cpu_matmul_grad_a_f32, l001_tensor_cpu_matmul_grad_b_f32
    };
#endif
#ifdef L001_TEST_TENSOR_BACKEND_TRACE
    static int traced = 0;
    if (!traced) { traced = 1; fprintf(stderr, "tensor_backend:%s\n", ops.name); }
#endif
    return &ops;
}

#if defined(L001_TENSOR_BACKEND_CUDA)
static void l001_cuda_free_buffer(uint64_t ptr, size_t bytes);
static int l001_cuda_zero_buffer(uint64_t ptr, size_t bytes);
static int l001_tensor_gpu_ensure_grad(l001_tensor_node *node);
static int l001_tensor_gpu_binary(l001_tensor_node *a, l001_tensor_node *b, uint8_t op, l001_tensor *out);
static int l001_tensor_gpu_unary(l001_tensor_node *a, uint8_t op, double scalar_arg, l001_tensor *out);
static int l001_tensor_gpu_layer_norm(l001_tensor_node *x, l001_tensor_node *g, l001_tensor_node *b, double eps, l001_tensor *out);
static int l001_tensor_gpu_embedding(l001_tensor_node *table, const size_t *ids, size_t len, l001_tensor *out);
static int l001_tensor_gpu_reshape(l001_tensor_node *a, size_t rows, size_t cols, l001_tensor *out);
static int l001_tensor_gpu_slice_cols(l001_tensor_node *a, size_t start_col, size_t width, l001_tensor *out);
static int l001_tensor_gpu_backward_node(l001_tensor_node *n);
static int l001_tensor_gpu_seed_root_grad(l001_tensor_node *root);
static int l001_tensor_gpu_sgd_step(l001_tensor_node *n, double lr);
static int l001_tensor_gpu_adamw_step(l001_tensor_node *p, l001_tensor_node *mn, l001_tensor_node *vn,
                                      double lr, double b1, double b2, double bc1, double bc2,
                                      double eps, double decay);
static int l001_tensor_gpu_grad_norm(l001_tensor_node *n, double *out);
static int l001_tensor_gpu_scale_grad(l001_tensor_node *n, double ratio);
#endif

static void l001_tensor_retain(l001_tensor_node *node) {
    if (!node) return;
    if (node->refs == UINT64_MAX) l001_trap(0);
    ++node->refs;
}

static void l001_tensor_release(l001_tensor_node *root) {
    if (!root) return;
    size_t cap = 32;
    size_t sp = 0;
    l001_tensor_node *inline_stack[32];
    l001_tensor_node **stack = inline_stack;
    stack[sp++] = root;
    while (sp > 0) {
        l001_tensor_node *n = stack[--sp];
        if (!n) continue;
        if (n->refs == 0) l001_trap(0);
        if (--n->refs != 0) continue;
        l001_tensor_node *a = n->lhs;
        l001_tensor_node *b = n->rhs;
        l001_tensor_node *c = n->aux;
        free(n->data_f64);
        free(n->grad_f64);
        free(n->data_f32);
        free(n->grad_f32);
        free(n->indices);
#if defined(L001_TENSOR_BACKEND_CUDA)
        if (n->device_kind == L001_TENSOR_DEV_GPU) {
            size_t elem_size = n->dtype == L001_TENSOR_DTYPE_F64 ? sizeof(double) : sizeof(float);
            if (n->device_data) l001_cuda_free_buffer(n->device_data, n->count * elem_size);
            if (n->device_grad) l001_cuda_free_buffer(n->device_grad, n->count * elem_size);
            if (n->device_indices) l001_cuda_free_buffer(n->device_indices, n->rows * sizeof(size_t));
        }
#endif
#ifdef L001_TEST_RESOURCE_TRACE
        fprintf(stderr, "resource_drop:tensor\n");
#endif
        free(n);
        if (a || b || c) {
            size_t need = sp + (a ? 1U : 0U) + (b ? 1U : 0U) + (c ? 1U : 0U);
            if (need > cap) {
                size_t next = cap * 2;
                while (next < need) next *= 2;
                l001_tensor_node **grown = NULL;
                if (stack == inline_stack) {
                    grown = (l001_tensor_node **)malloc(next * sizeof(l001_tensor_node *));
                    if (grown) memcpy(grown, inline_stack, sp * sizeof(l001_tensor_node *));
                } else {
                    grown = (l001_tensor_node **)realloc(stack, next * sizeof(l001_tensor_node *));
                }
                if (!grown) l001_trap(0);
                stack = grown;
                cap = next;
            }
            if (a) stack[sp++] = a;
            if (b) stack[sp++] = b;
            if (c) stack[sp++] = c;
        }
    }
    if (stack != inline_stack) free(stack);
}
)C",
R"C(
static int l001_tensor_alloc3(size_t rows, size_t cols, uint8_t dtype, uint8_t requires_grad,
                              uint8_t op, l001_tensor_node *lhs, l001_tensor_node *rhs,
                              l001_tensor_node *aux, double scalar_arg, l001_tensor_node **out) {
    *out = NULL;
    if (rows == 0 || cols == 0 || rows > SIZE_MAX / cols) return L001_TENSOR_ERR_INVALID_SHAPE;
    size_t count = rows * cols;
    size_t elem_size = dtype == L001_TENSOR_DTYPE_F64 ? sizeof(double) : sizeof(float);
    if (count > SIZE_MAX / elem_size) return L001_TENSOR_ERR_INVALID_SHAPE;
#ifdef L001_TEST_TENSOR_FAIL_ALLOC
    return L001_TENSOR_ERR_OOM;
#endif
    l001_tensor_node *node = (l001_tensor_node *)calloc(1, sizeof(l001_tensor_node));
    if (!node) return L001_TENSOR_ERR_OOM;
    node->refs = 1;
    node->dtype = dtype;
    node->requires_grad = requires_grad ? 1 : 0;
    node->op = op;
    node->rows = rows;
    node->cols = cols;
    node->count = count;
    node->scalar_arg = scalar_arg;
    if (dtype == L001_TENSOR_DTYPE_F64) {
        node->data_f64 = (double *)calloc(count, sizeof(double));
        if (!node->data_f64) { free(node); return L001_TENSOR_ERR_OOM; }
    } else {
        node->data_f32 = (float *)calloc(count, sizeof(float));
        if (!node->data_f32) { free(node); return L001_TENSOR_ERR_OOM; }
    }
    if (node->requires_grad) {
        if (lhs) { l001_tensor_retain(lhs); node->lhs = lhs; node->lhs_version = lhs->data_version; }
        if (rhs) { l001_tensor_retain(rhs); node->rhs = rhs; node->rhs_version = rhs->data_version; }
        if (aux) { l001_tensor_retain(aux); node->aux = aux; node->aux_version = aux->data_version; }
    }
    *out = node;
    return -1;
}

static int l001_tensor_alloc(size_t rows, size_t cols, uint8_t dtype, uint8_t requires_grad,
                             uint8_t op, l001_tensor_node *lhs, l001_tensor_node *rhs,
                             double scalar_arg, l001_tensor_node **out) {
    return l001_tensor_alloc3(rows, cols, dtype, requires_grad, op, lhs, rhs, NULL, scalar_arg, out);
}

static int l001_tensor_ensure_grad(l001_tensor_node *node) {
    if (!node || !node->requires_grad) return -1;
    if (node->dtype == L001_TENSOR_DTYPE_F64) {
        if (!node->grad_f64) {
            node->grad_f64 = (double *)calloc(node->count, sizeof(double));
            if (!node->grad_f64) return L001_TENSOR_ERR_OOM;
        }
    } else {
        if (!node->grad_f32) {
            node->grad_f32 = (float *)calloc(node->count, sizeof(float));
            if (!node->grad_f32) return L001_TENSOR_ERR_OOM;
        }
    }
    return -1;
}

static int l001_tensor_from_f64(size_t rows, size_t cols, const double *data, size_t len,
                                uint8_t requires_grad, l001_tensor *out) {
    out->node = NULL;
    if (rows == 0 || cols == 0 || rows > SIZE_MAX / cols || rows * cols != len)
        return L001_TENSOR_ERR_INVALID_SHAPE;
    l001_tensor_node *node = NULL;
    int err = l001_tensor_alloc(rows, cols, L001_TENSOR_DTYPE_F64, requires_grad,
                                L001_TOP_LEAF, NULL, NULL, 0.0, &node);
    if (err >= 0) return err;
    memcpy(node->data_f64, data, len * sizeof(double));
    out->node = node;
    return -1;
}

static int l001_tensor_from_f32(size_t rows, size_t cols, const float *data, size_t len,
                                uint8_t requires_grad, l001_tensor *out) {
    out->node = NULL;
    if (rows == 0 || cols == 0 || rows > SIZE_MAX / cols || rows * cols != len)
        return L001_TENSOR_ERR_INVALID_SHAPE;
    l001_tensor_node *node = NULL;
    int err = l001_tensor_alloc(rows, cols, L001_TENSOR_DTYPE_F32, requires_grad,
)C",
R"C(                                L001_TOP_LEAF, NULL, NULL, 0.0, &node);
    if (err >= 0) return err;
    memcpy(node->data_f32, data, len * sizeof(float));
    out->node = node;
    return -1;
}

static int l001_tensor_binary(const l001_tensor *a_in, const l001_tensor *b_in,
                              uint8_t op, l001_tensor *out) {
    out->node = NULL;
    l001_tensor_node *a = a_in->node;
    l001_tensor_node *b = b_in->node;
    if (!a || !b) return L001_TENSOR_ERR_INVALID_OP;
    if (a->device_kind != b->device_kind) return L001_TENSOR_ERR_DEVICE_MISMATCH;
    if (a->dtype != b->dtype) return L001_TENSOR_ERR_DTYPE_MISMATCH;
    if (a->device_kind == L001_TENSOR_DEV_GPU) {
#if defined(L001_TENSOR_BACKEND_CUDA)
        return l001_tensor_gpu_binary(a, b, op, out);
#else
        return L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
#endif
    }
    uint8_t req = (a->requires_grad || b->requires_grad) ? 1 : 0;
    l001_tensor_node *node = NULL;
    if (op == L001_TOP_ADD || op == L001_TOP_SUB || op == L001_TOP_MUL) {
        if (a->rows != b->rows || a->cols != b->cols) return L001_TENSOR_ERR_SHAPE_MISMATCH;
        int err = l001_tensor_alloc(a->rows, a->cols, a->dtype, req, op, a, b, 0.0, &node);
        if (err >= 0) return err;
        if (a->dtype == L001_TENSOR_DTYPE_F64) {
            for (size_t i = 0; i < node->count; ++i) {
                if (op == L001_TOP_ADD) node->data_f64[i] = a->data_f64[i] + b->data_f64[i];
                else if (op == L001_TOP_SUB) node->data_f64[i] = a->data_f64[i] - b->data_f64[i];
                else node->data_f64[i] = a->data_f64[i] * b->data_f64[i];
            }
        } else {
            for (size_t i = 0; i < node->count; ++i) {
                if (op == L001_TOP_ADD) node->data_f32[i] = a->data_f32[i] + b->data_f32[i];
                else if (op == L001_TOP_SUB) node->data_f32[i] = a->data_f32[i] - b->data_f32[i];
                else node->data_f32[i] = a->data_f32[i] * b->data_f32[i];
            }
        }
    } else if (op == L001_TOP_MATMUL) {
        if (a->cols != b->rows) return L001_TENSOR_ERR_SHAPE_MISMATCH;
        int err = l001_tensor_alloc(a->rows, b->cols, a->dtype, req, op, a, b, 0.0, &node);
        if (err >= 0) return err;
        size_t M = a->rows, K = a->cols, N = b->cols;
        const l001_tensor_ops *ops = l001_tensor_backend_ops();
        if (a->dtype == L001_TENSOR_DTYPE_F64)
            ops->matmul_f64(M, K, N, a->data_f64, b->data_f64, node->data_f64);
        else
            ops->matmul_f32(M, K, N, a->data_f32, b->data_f32, node->data_f32);
    } else if (op == L001_TOP_ADD_BIAS) {
        if (b->rows != 1 || b->cols != a->cols) return L001_TENSOR_ERR_SHAPE_MISMATCH;
        int err = l001_tensor_alloc(a->rows, a->cols, a->dtype, req, op, a, b, 0.0, &node);
        if (err >= 0) return err;
        if (a->dtype == L001_TENSOR_DTYPE_F64) {
            for (size_t r = 0; r < a->rows; ++r)
                for (size_t c = 0; c < a->cols; ++c)
                    node->data_f64[r * a->cols + c] = a->data_f64[r * a->cols + c] + b->data_f64[c];
        } else {
            for (size_t r = 0; r < a->rows; ++r)
                for (size_t c = 0; c < a->cols; ++c)
                    node->data_f32[r * a->cols + c] = a->data_f32[r * a->cols + c] + b->data_f32[c];
        }
    } else if (op == L001_TOP_MSE_LOSS) {
        if (a->rows != b->rows || a->cols != b->cols) return L001_TENSOR_ERR_SHAPE_MISMATCH;
        int err = l001_tensor_alloc(1, 1, a->dtype, req, op, a, b, 0.0, &node);
        if (err >= 0) return err;
        if (a->dtype == L001_TENSOR_DTYPE_F64) {
            double acc = 0.0;
            for (size_t i = 0; i < a->count; ++i) {
                double diff = a->data_f64[i] - b->data_f64[i];
                acc += diff * diff;
            }
            node->data_f64[0] = acc / (double)a->count;
        } else {
            float acc = 0.0f;
            for (size_t i = 0; i < a->count; ++i) {
                float diff = a->data_f32[i] - b->data_f32[i];
                acc += diff * diff;
            }
            node->data_f32[0] = acc / (float)a->count;
        }
    } else if (op == L001_TOP_SOFTMAX_CE_LOSS) {
        if (a->rows != b->rows || a->cols != b->cols) return L001_TENSOR_ERR_SHAPE_MISMATCH;
        int err = l001_tensor_alloc(1, 1, a->dtype, req, op, a, b, 0.0, &node);
        if (err >= 0) return err;
        size_t B = a->rows, C = a->cols;
        if (a->dtype == L001_TENSOR_DTYPE_F64) {
            double total = 0.0;
            for (size_t r = 0; r < B; ++r) {
                const double *row = a->data_f64 + r * C;
                const double *tgt = b->data_f64 + r * C;
                double mx = row[0];
                for (size_t c = 1; c < C; ++c) if (row[c] > mx) mx = row[c];
                double sum_exp = 0.0;
                for (size_t c = 0; c < C; ++c) sum_exp += exp(row[c] - mx);
                double log_shifted_sum = log(sum_exp);
                for (size_t c = 0; c < C; ++c) {
                    if (tgt[c] != 0) total -= tgt[c] * ((row[c] - mx) - log_shifted_sum);
                }
            }
            node->data_f64[0] = total / (double)B;
        } else {
            float total = 0.0f;
            for (size_t r = 0; r < B; ++r) {
                const float *row = a->data_f32 + r * C;
                const float *tgt = b->data_f32 + r * C;
                float mx = row[0];
                for (size_t c = 1; c < C; ++c) if (row[c] > mx) mx = row[c];
                float sum_exp = 0.0f;
                for (size_t c = 0; c < C; ++c) sum_exp += expf(row[c] - mx);
                float log_shifted_sum = logf(sum_exp);
                for (size_t c = 0; c < C; ++c) {
                    if (tgt[c] != 0) total -= tgt[c] * ((row[c] - mx) - log_shifted_sum);
                }
            }
            node->data_f32[0] = total / (float)B;
        }
    } else if (op == L001_TOP_CONCAT_COLS) {
        if (a->rows != b->rows) return L001_TENSOR_ERR_SHAPE_MISMATCH;
        if (a->cols > SIZE_MAX - b->cols) return L001_TENSOR_ERR_INVALID_SHAPE;
        size_t R = a->rows, C1 = a->cols, C2 = b->cols, C = C1 + C2;
        int err = l001_tensor_alloc(R, C, a->dtype, req, op, a, b, 0.0, &node);
        if (err >= 0) return err;
        if (a->dtype == L001_TENSOR_DTYPE_F64) {
            for (size_t r = 0; r < R; ++r) {
                memcpy(node->data_f64 + r * C, a->data_f64 + r * C1, C1 * sizeof(double));
                memcpy(node->data_f64 + r * C + C1, b->data_f64 + r * C2, C2 * sizeof(double));
            }
        } else {
            for (size_t r = 0; r < R; ++r) {
                memcpy(node->data_f32 + r * C, a->data_f32 + r * C1, C1 * sizeof(float));
                memcpy(node->data_f32 + r * C + C1, b->data_f32 + r * C2, C2 * sizeof(float));
            }
        }
    } else {
        return L001_TENSOR_ERR_INVALID_OP;
    }
    out->node = node;
    return -1;
}

static int l001_tensor_unary(const l001_tensor *a_in, uint8_t op, double scalar_arg, l001_tensor *out) {
    out->node = NULL;
    l001_tensor_node *a = a_in->node;
    if (!a) return L001_TENSOR_ERR_INVALID_OP;
    if (a->device_kind == L001_TENSOR_DEV_GPU) {
#if defined(L001_TENSOR_BACKEND_CUDA)
        return l001_tensor_gpu_unary(a, op, scalar_arg, out);
#else
        return L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
#endif
    }
    size_t rows = (op == L001_TOP_SUM || op == L001_TOP_MEAN) ? 1U :
                  (op == L001_TOP_TRANSPOSE) ? a->cols : a->rows;
    size_t cols = (op == L001_TOP_SUM || op == L001_TOP_MEAN) ? 1U :
                  (op == L001_TOP_TRANSPOSE) ? a->rows : a->cols;
    l001_tensor_node *node = NULL;
    int err = l001_tensor_alloc(rows, cols, a->dtype, a->requires_grad, op, a, NULL, scalar_arg, &node);
    if (err >= 0) return err;
    if (a->dtype == L001_TENSOR_DTYPE_F64) {
        if (op == L001_TOP_SCALE) {
            for (size_t i = 0; i < a->count; ++i) node->data_f64[i] = a->data_f64[i] * scalar_arg;
        } else if (op == L001_TOP_TANH) {
            for (size_t i = 0; i < a->count; ++i) node->data_f64[i] = tanh(a->data_f64[i]);
        } else if (op == L001_TOP_RELU) {
            for (size_t i = 0; i < a->count; ++i) node->data_f64[i] = a->data_f64[i] > 0.0 ? a->data_f64[i] : 0.0;
        } else if (op == L001_TOP_SUM || op == L001_TOP_MEAN) {
            double acc = 0.0;
            for (size_t i = 0; i < a->count; ++i) acc += a->data_f64[i];
            node->data_f64[0] = op == L001_TOP_MEAN ? acc / (double)a->count : acc;
        } else if (op == L001_TOP_TRANSPOSE) {
            for (size_t r = 0; r < a->rows; ++r)
                for (size_t c = 0; c < a->cols; ++c)
                    node->data_f64[c * a->rows + r] = a->data_f64[r * a->cols + c];
        } else if (op == L001_TOP_SOFTMAX) {
            size_t R = a->rows, C = a->cols;
            for (size_t r = 0; r < R; ++r) {
                const double *src = a->data_f64 + r * C;
                double *dst = node->data_f64 + r * C;
                double mx = src[0];
                for (size_t c = 1; c < C; ++c) if (src[c] > mx) mx = src[c];
                double sum = 0.0;
                for (size_t c = 0; c < C; ++c) { dst[c] = exp(src[c] - mx); sum += dst[c]; }
                for (size_t c = 0; c < C; ++c) dst[c] /= sum;
            }
        } else if (op == L001_TOP_GELU) {
            const double k = 0.79788456080286535588;
            const double c = 0.044715;
            for (size_t i = 0; i < a->count; ++i) {
                double x = a->data_f64[i];
                double u = k * (x + c * x * x * x);
                node->data_f64[i] = 0.5 * x * (1.0 + tanh(u));
            }
        }
    } else {
        if (op == L001_TOP_SCALE) {
            float s = (float)scalar_arg;
            for (size_t i = 0; i < a->count; ++i) node->data_f32[i] = a->data_f32[i] * s;
        } else if (op == L001_TOP_TANH) {
            for (size_t i = 0; i < a->count; ++i) node->data_f32[i] = tanhf(a->data_f32[i]);
        } else if (op == L001_TOP_RELU) {
            for (size_t i = 0; i < a->count; ++i) node->data_f32[i] = a->data_f32[i] > 0.0f ? a->data_f32[i] : 0.0f;
        } else if (op == L001_TOP_SUM || op == L001_TOP_MEAN) {
            float acc = 0.0f;
            for (size_t i = 0; i < a->count; ++i) acc += a->data_f32[i];
            node->data_f32[0] = op == L001_TOP_MEAN ? acc / (float)a->count : acc;
        } else if (op == L001_TOP_TRANSPOSE) {
            for (size_t r = 0; r < a->rows; ++r)
                for (size_t c = 0; c < a->cols; ++c)
                    node->data_f32[c * a->rows + r] = a->data_f32[r * a->cols + c];
)C",
R"C(        } else if (op == L001_TOP_SOFTMAX) {
            size_t R = a->rows, C = a->cols;
            for (size_t r = 0; r < R; ++r) {
                const float *src = a->data_f32 + r * C;
                float *dst = node->data_f32 + r * C;
                float mx = src[0];
                for (size_t c = 1; c < C; ++c) if (src[c] > mx) mx = src[c];
                float sum = 0.0f;
                for (size_t c = 0; c < C; ++c) { dst[c] = expf(src[c] - mx); sum += dst[c]; }
                for (size_t c = 0; c < C; ++c) dst[c] /= sum;
            }
        } else if (op == L001_TOP_GELU) {
            const float k = 0.7978845608f;
            const float c = 0.044715f;
            for (size_t i = 0; i < a->count; ++i) {
                float x = a->data_f32[i];
                float u = k * (x + c * x * x * x);
                node->data_f32[i] = 0.5f * x * (1.0f + tanhf(u));
            }
        }
    }
    out->node = node;
    return -1;
}

/* Keep F32 row statistics in F64 throughout forward and backward. A mean
   halfway between adjacent F32 values must remain representable. */
typedef struct { double mean, inv_std; } l001_f32_row_stats;

static l001_f32_row_stats l001_layer_norm_stats_f32(const float *row, size_t cols, double eps) {
    double sum = 0.0;
    for (size_t c = 0; c < cols; ++c) sum += (double)row[c];
    double mean = sum / (double)cols;
    double squared = 0.0;
    for (size_t c = 0; c < cols; ++c) {
        double centered = (double)row[c] - mean;
        squared += centered * centered;
    }
    return (l001_f32_row_stats){mean, 1.0 / sqrt(squared / (double)cols + eps)};
}

static int l001_tensor_layer_norm(const l001_tensor *x_in, const l001_tensor *g_in,
                                  const l001_tensor *b_in, double eps, l001_tensor *out) {
    out->node = NULL;
    l001_tensor_node *x = x_in->node;
    l001_tensor_node *g = g_in->node;
    l001_tensor_node *b = b_in->node;
    if (!x || !g || !b) return L001_TENSOR_ERR_INVALID_OP;
    if (!(isfinite(eps) && eps > 0.0)) return L001_TENSOR_ERR_INVALID_OP;
    if (x->device_kind != g->device_kind || x->device_kind != b->device_kind)
        return L001_TENSOR_ERR_DEVICE_MISMATCH;
    if (x->dtype != g->dtype || x->dtype != b->dtype) return L001_TENSOR_ERR_DTYPE_MISMATCH;
    if (g->rows != 1 || g->cols != x->cols || b->rows != 1 || b->cols != x->cols)
        return L001_TENSOR_ERR_SHAPE_MISMATCH;
    if (x->device_kind == L001_TENSOR_DEV_GPU) {
#if defined(L001_TENSOR_BACKEND_CUDA)
        return l001_tensor_gpu_layer_norm(x, g, b, eps, out);
#else
        return L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
#endif
    }
    uint8_t req = (x->requires_grad || g->requires_grad || b->requires_grad) ? 1 : 0;
    l001_tensor_node *node = NULL;
    int err = l001_tensor_alloc3(x->rows, x->cols, x->dtype, req,
                                 L001_TOP_LAYER_NORM, x, g, b, eps, &node);
    if (err >= 0) return err;
    size_t R = x->rows, C = x->cols;
    if (x->dtype == L001_TENSOR_DTYPE_F64) {
        for (size_t r = 0; r < R; ++r) {
            const double *row = x->data_f64 + r * C;
            double *dst = node->data_f64 + r * C;
            double mean = 0.0;
            for (size_t c = 0; c < C; ++c) mean += row[c];
            mean /= (double)C;
            double var = 0.0;
            for (size_t c = 0; c < C; ++c) { double d = row[c] - mean; var += d * d; }
            var /= (double)C;
            double inv_std = 1.0 / sqrt(var + eps);
            for (size_t c = 0; c < C; ++c) {
                double xh = (row[c] - mean) * inv_std;
                dst[c] = xh * g->data_f64[c] + b->data_f64[c];
            }
        }
    } else {
        for (size_t r = 0; r < R; ++r) {
            const float *row = x->data_f32 + r * C;
            float *dst = node->data_f32 + r * C;
            l001_f32_row_stats stats = l001_layer_norm_stats_f32(row, C, eps);
            for (size_t c = 0; c < C; ++c) {
                double xh = ((double)row[c] - stats.mean) * stats.inv_std;
                dst[c] = (float)(xh * g->data_f32[c] + b->data_f32[c]);
            }
        }
    }
    out->node = node;
    return -1;
}
)C",
R"C(
static int l001_tensor_embedding(const l001_tensor *table_in, const size_t *ids, size_t len,
                                 l001_tensor *out) {
    out->node = NULL;
    l001_tensor_node *table = table_in->node;
    if (!table) return L001_TENSOR_ERR_INVALID_OP;
    if (len == 0) return L001_TENSOR_ERR_INVALID_SHAPE;
    for (size_t t = 0; t < len; ++t) {
        if (ids[t] >= table->rows) return L001_TENSOR_ERR_INVALID_SHAPE;
    }
    if (table->device_kind == L001_TENSOR_DEV_GPU) {
#if defined(L001_TENSOR_BACKEND_CUDA)
        return l001_tensor_gpu_embedding(table, ids, len, out);
#else
        return L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
#endif
    }
    l001_tensor_node *node = NULL;
    int err = l001_tensor_alloc3(len, table->cols, table->dtype, table->requires_grad,
                                 L001_TOP_EMBEDDING, table, NULL, NULL, 0.0, &node);
    if (err >= 0) return err;
    if (node->requires_grad) {
        node->indices = (size_t *)malloc(len * sizeof(size_t));
        if (!node->indices) {
            l001_tensor_release(node);
            return L001_TENSOR_ERR_OOM;
        }
        memcpy(node->indices, ids, len * sizeof(size_t));
    }
    size_t D = table->cols;
    if (table->dtype == L001_TENSOR_DTYPE_F64) {
        for (size_t t = 0; t < len; ++t)
            memcpy(node->data_f64 + t * D, table->data_f64 + ids[t] * D, D * sizeof(double));
    } else {
        for (size_t t = 0; t < len; ++t)
            memcpy(node->data_f32 + t * D, table->data_f32 + ids[t] * D, D * sizeof(float));
    }
    out->node = node;
    return -1;
}

static int l001_tensor_reshape(const l001_tensor *a_in, size_t rows, size_t cols, l001_tensor *out) {
    out->node = NULL;
    l001_tensor_node *a = a_in->node;
    if (!a) return L001_TENSOR_ERR_INVALID_OP;
    if (rows == 0 || cols == 0 || rows > SIZE_MAX / cols || rows * cols != a->count)
        return L001_TENSOR_ERR_INVALID_SHAPE;
    if (a->device_kind == L001_TENSOR_DEV_GPU) {
#if defined(L001_TENSOR_BACKEND_CUDA)
        return l001_tensor_gpu_reshape(a, rows, cols, out);
#else
        return L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
#endif
    }
    l001_tensor_node *node = NULL;
    int err = l001_tensor_alloc(rows, cols, a->dtype, a->requires_grad,
                                L001_TOP_RESHAPE, a, NULL, 0.0, &node);
    if (err >= 0) return err;
    if (a->dtype == L001_TENSOR_DTYPE_F64)
        memcpy(node->data_f64, a->data_f64, a->count * sizeof(double));
    else
        memcpy(node->data_f32, a->data_f32, a->count * sizeof(float));
    out->node = node;
    return -1;
}

static int l001_tensor_slice_cols(const l001_tensor *a_in, size_t start_col, size_t width,
                                  l001_tensor *out) {
    out->node = NULL;
    l001_tensor_node *a = a_in->node;
    if (!a) return L001_TENSOR_ERR_INVALID_OP;
    if (width == 0 || start_col > a->cols || width > a->cols - start_col)
        return L001_TENSOR_ERR_INVALID_SHAPE;
    if (a->device_kind == L001_TENSOR_DEV_GPU) {
#if defined(L001_TENSOR_BACKEND_CUDA)
        return l001_tensor_gpu_slice_cols(a, start_col, width, out);
#else
        return L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
#endif
    }
    l001_tensor_node *node = NULL;
    int err = l001_tensor_alloc(a->rows, width, a->dtype, a->requires_grad,
                                L001_TOP_SLICE_COLS, a, NULL, 0.0, &node);
    if (err >= 0) return err;
    node->slice_start = start_col;
    size_t R = a->rows, C = a->cols;
    if (a->dtype == L001_TENSOR_DTYPE_F64) {
        for (size_t r = 0; r < R; ++r)
            memcpy(node->data_f64 + r * width, a->data_f64 + r * C + start_col, width * sizeof(double));
    } else {
        for (size_t r = 0; r < R; ++r)
            memcpy(node->data_f32 + r * width, a->data_f32 + r * C + start_col, width * sizeof(float));
    }
    out->node = node;
    return -1;
}

static int l001_tensor_backward(l001_tensor *loss_in) {
    l001_tensor_node *root = loss_in->node;
    if (!root) return L001_TENSOR_ERR_INVALID_OP;
    if (root->rows != 1 || root->cols != 1) return L001_TENSOR_ERR_INVALID_OP;
    if (!root->requires_grad) return L001_TENSOR_ERR_NO_GRAD;

    /* Iterative post-order DFS to build topological order. */
    typedef struct { l001_tensor_node *node; uint8_t expanded; } l001_dfs_frame;
    size_t dfs_cap = 32, dfs_len = 0;
    size_t vis_cap = 32, vis_len = 0;
    size_t topo_cap = 32, topo_len = 0;
    l001_dfs_frame *dfs = (l001_dfs_frame *)malloc(dfs_cap * sizeof(l001_dfs_frame));
    l001_tensor_node **visited = (l001_tensor_node **)malloc(vis_cap * sizeof(l001_tensor_node *));
    l001_tensor_node **topo = (l001_tensor_node **)malloc(topo_cap * sizeof(l001_tensor_node *));
    if (!dfs || !visited || !topo) {
        free(dfs); free(visited); free(topo);
        return L001_TENSOR_ERR_OOM;
    }
    int status = -1;
    dfs[dfs_len++] = (l001_dfs_frame){root, 0};
    while (dfs_len > 0) {
        l001_dfs_frame cur = dfs[--dfs_len];
        if (!cur.node || !cur.node->requires_grad) continue;
        if (cur.expanded) {
            if (topo_len == topo_cap) {
                topo_cap *= 2;
                l001_tensor_node **g = (l001_tensor_node **)realloc(topo, topo_cap * sizeof(l001_tensor_node *));
                if (!g) { status = L001_TENSOR_ERR_OOM; break; }
                topo = g;
            }
            topo[topo_len++] = cur.node;
            continue;
        }
        /* Validate every saved operand, including optimizer state without gradients.
           Graph discovery completes before any existing gradient is changed. */
        l001_tensor_node *n = cur.node;
        if ((n->lhs && n->lhs->data_version != n->lhs_version) ||
            (n->rhs && n->rhs->data_version != n->rhs_version) ||
            (n->aux && n->aux->data_version != n->aux_version)) {
            status = L001_TENSOR_ERR_INVALID_OP;
            break;
        }
        int seen = 0;
        for (size_t i = 0; i < vis_len; ++i) {
            if (visited[i] == cur.node) { seen = 1; break; }
        }
        if (seen) continue;
        if (vis_len == vis_cap) {
            vis_cap *= 2;
            l001_tensor_node **g = (l001_tensor_node **)realloc(visited, vis_cap * sizeof(l001_tensor_node *));
            if (!g) { status = L001_TENSOR_ERR_OOM; break; }
            visited = g;
        }
        visited[vis_len++] = cur.node;
        if (dfs_len + 4 > dfs_cap) {
            dfs_cap = (dfs_len + 4) * 2;
            l001_dfs_frame *g = (l001_dfs_frame *)realloc(dfs, dfs_cap * sizeof(l001_dfs_frame));
            if (!g) { status = L001_TENSOR_ERR_OOM; break; }
            dfs = g;
        }
        dfs[dfs_len++] = (l001_dfs_frame){cur.node, 1};
        if (cur.node->aux && cur.node->aux->requires_grad) dfs[dfs_len++] = (l001_dfs_frame){cur.node->aux, 0};
        if (cur.node->rhs && cur.node->rhs->requires_grad) dfs[dfs_len++] = (l001_dfs_frame){cur.node->rhs, 0};
        if (cur.node->lhs && cur.node->lhs->requires_grad) dfs[dfs_len++] = (l001_dfs_frame){cur.node->lhs, 0};
    }
    if (status < 0 && root->device_kind == L001_TENSOR_DEV_GPU) {
#if defined(L001_TENSOR_BACKEND_CUDA)
        for (size_t i = 0; i < topo_len; ++i) {
            l001_tensor_node *n = topo[i];
            int err = l001_tensor_gpu_ensure_grad(n);
            if (err >= 0) { status = err; break; }
            if (n->op != L001_TOP_LEAF) {
                size_t es = n->dtype == L001_TENSOR_DTYPE_F64 ? sizeof(double) : sizeof(float);
                err = l001_cuda_zero_buffer(n->device_grad, n->count * es);
                if (err >= 0) { status = err; break; }
            }
        }
        if (status < 0) status = l001_tensor_gpu_seed_root_grad(root);
        for (size_t idx = topo_len; status < 0 && idx > 0; --idx) {
            status = l001_tensor_gpu_backward_node(topo[idx - 1]);
        }
#else
        status = L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
#endif
        free(dfs);
        free(visited);
        free(topo);
        return status;
    }
    if (status < 0) {
        for (size_t i = 0; i < topo_len; ++i) {
            l001_tensor_node *n = topo[i];
            int err = l001_tensor_ensure_grad(n);
            if (err >= 0) { status = err; break; }
            if (n->op != L001_TOP_LEAF) {
                if (n->dtype == L001_TENSOR_DTYPE_F64) memset(n->grad_f64, 0, n->count * sizeof(double));
                else memset(n->grad_f32, 0, n->count * sizeof(float));
            }
        }
    }
    if (status < 0) {
        if (root->dtype == L001_TENSOR_DTYPE_F64) root->grad_f64[0] += 1.0;
        else root->grad_f32[0] += 1.0f;
        for (size_t idx = topo_len; idx > 0; --idx) {
            l001_tensor_node *n = topo[idx - 1];
)C",
R"C(            l001_tensor_node *a = n->lhs;
            l001_tensor_node *b = n->rhs;
            l001_tensor_node *aux = n->aux;
            if (n->op == L001_TOP_LEAF) continue;
            if (n->dtype == L001_TENSOR_DTYPE_F64) {
                const double *dout = n->grad_f64;
                if (n->op == L001_TOP_ADD) {
                    if (a && a->requires_grad) for (size_t i = 0; i < n->count; ++i) a->grad_f64[i] += dout[i];
                    if (b && b->requires_grad) for (size_t i = 0; i < n->count; ++i) b->grad_f64[i] += dout[i];
                } else if (n->op == L001_TOP_SUB) {
                    if (a && a->requires_grad) for (size_t i = 0; i < n->count; ++i) a->grad_f64[i] += dout[i];
                    if (b && b->requires_grad) for (size_t i = 0; i < n->count; ++i) b->grad_f64[i] -= dout[i];
                } else if (n->op == L001_TOP_MUL) {
                    if (a && a->requires_grad) for (size_t i = 0; i < n->count; ++i) a->grad_f64[i] += dout[i] * b->data_f64[i];
                    if (b && b->requires_grad) for (size_t i = 0; i < n->count; ++i) b->grad_f64[i] += dout[i] * a->data_f64[i];
                } else if (n->op == L001_TOP_MATMUL) {
                    size_t M = a->rows, K = a->cols, N = b->cols;
                    const l001_tensor_ops *ops = l001_tensor_backend_ops();
                    if (a && a->requires_grad) ops->matmul_grad_a_f64(M, K, N, dout, b->data_f64, a->grad_f64);
                    if (b && b->requires_grad) ops->matmul_grad_b_f64(M, K, N, a->data_f64, dout, b->grad_f64);
                } else if (n->op == L001_TOP_ADD_BIAS) {
                    if (a && a->requires_grad) for (size_t i = 0; i < n->count; ++i) a->grad_f64[i] += dout[i];
                    if (b && b->requires_grad) {
                        for (size_t r = 0; r < n->rows; ++r)
                            for (size_t c = 0; c < n->cols; ++c)
                                b->grad_f64[c] += dout[r * n->cols + c];
                    }
                } else if (n->op == L001_TOP_SCALE) {
                    if (a && a->requires_grad) for (size_t i = 0; i < n->count; ++i) a->grad_f64[i] += dout[i] * n->scalar_arg;
                } else if (n->op == L001_TOP_TANH) {
                    if (a && a->requires_grad) {
                        for (size_t i = 0; i < n->count; ++i) {
                            double t = n->data_f64[i];
                            a->grad_f64[i] += dout[i] * (1.0 - t * t);
                        }
                    }
                } else if (n->op == L001_TOP_RELU) {
                    if (a && a->requires_grad) {
                        for (size_t i = 0; i < n->count; ++i)
                            if (a->data_f64[i] > 0.0) a->grad_f64[i] += dout[i];
                    }
                } else if (n->op == L001_TOP_SUM) {
                    if (a && a->requires_grad) for (size_t i = 0; i < a->count; ++i) a->grad_f64[i] += dout[0];
                } else if (n->op == L001_TOP_MEAN) {
                    if (a && a->requires_grad) {
                        double g = dout[0] / (double)a->count;
                        for (size_t i = 0; i < a->count; ++i) a->grad_f64[i] += g;
                    }
                } else if (n->op == L001_TOP_MSE_LOSS) {
                    double scale = dout[0] * (2.0 / (double)a->count);
                    for (size_t i = 0; i < a->count; ++i) {
                        double diff = a->data_f64[i] - b->data_f64[i];
                        if (a && a->requires_grad) a->grad_f64[i] += scale * diff;
                        if (b && b->requires_grad) b->grad_f64[i] -= scale * diff;
                    }
                } else if (n->op == L001_TOP_SOFTMAX_CE_LOSS) {
                    size_t B = a->rows, C = a->cols;
                    double inv_b = dout[0] / (double)B;
                    for (size_t r = 0; r < B; ++r) {
                        const double *row = a->data_f64 + r * C;
                        const double *tgt = b->data_f64 + r * C;
                        double mx = row[0];
                        for (size_t c = 1; c < C; ++c) if (row[c] > mx) mx = row[c];
                        double sum_exp = 0.0, tgt_sum = 0.0;
                        for (size_t c = 0; c < C; ++c) { sum_exp += exp(row[c] - mx); tgt_sum += tgt[c]; }
                        double log_shifted_sum = log(sum_exp);
                        for (size_t c = 0; c < C; ++c) {
                            double log_p = (row[c] - mx) - log_shifted_sum;
                            double p = exp(log_p);
                            if (a && a->requires_grad) a->grad_f64[r * C + c] += inv_b * (p * tgt_sum - tgt[c]);
                            if (b && b->requires_grad) b->grad_f64[r * C + c] += -inv_b * log_p;
                        }
                    }
                } else if (n->op == L001_TOP_TRANSPOSE) {
                    if (a && a->requires_grad) {
                        size_t R = a->rows, C = a->cols;
                        for (size_t r = 0; r < R; ++r)
                            for (size_t c = 0; c < C; ++c)
                                a->grad_f64[r * C + c] += dout[c * R + r];
                    }
                } else if (n->op == L001_TOP_SOFTMAX) {
                    if (a && a->requires_grad) {
                        size_t R = n->rows, C = n->cols;
                        for (size_t r = 0; r < R; ++r) {
                            const double *p = n->data_f64 + r * C;
                            const double *dr = dout + r * C;
                            double dot = 0.0;
                            for (size_t c = 0; c < C; ++c) dot += dr[c] * p[c];
                            for (size_t c = 0; c < C; ++c) a->grad_f64[r * C + c] += p[c] * (dr[c] - dot);
                        }
                    }
                } else if (n->op == L001_TOP_GELU) {
                    if (a && a->requires_grad) {
                        const double k = 0.79788456080286535588;
                        const double gc = 0.044715;
                        for (size_t i = 0; i < n->count; ++i) {
                            double x = a->data_f64[i];
                            double x2 = x * x;
                            double u = k * (x + gc * x2 * x);
                            double t = tanh(u);
                            double du = k * (1.0 + 3.0 * gc * x2);
                            double dy = 0.5 * (1.0 + t) + 0.5 * x * (1.0 - t * t) * du;
                            a->grad_f64[i] += dout[i] * dy;
                        }
                    }
                } else if (n->op == L001_TOP_LAYER_NORM) {
                    size_t R = a->rows, C = a->cols;
                    double eps = n->scalar_arg;
                    for (size_t r = 0; r < R; ++r) {
                        const double *row = a->data_f64 + r * C;
                        const double *dr = dout + r * C;
                        double mean = 0.0;
                        for (size_t c = 0; c < C; ++c) mean += row[c];
                        mean /= (double)C;
                        double var = 0.0;
                        for (size_t c = 0; c < C; ++c) { double d = row[c] - mean; var += d * d; }
                        var /= (double)C;
                        double inv_std = 1.0 / sqrt(var + eps);
                        double sum_dxhat = 0.0, sum_dxhat_xhat = 0.0;
                        for (size_t c = 0; c < C; ++c) {
                            double xh = (row[c] - mean) * inv_std;
                            double dxh = dr[c] * b->data_f64[c];
                            sum_dxhat += dxh;
                            sum_dxhat_xhat += dxh * xh;
                            if (b && b->requires_grad) b->grad_f64[c] += dr[c] * xh;
                            if (aux && aux->requires_grad) aux->grad_f64[c] += dr[c];
                        }
                        if (a && a->requires_grad) {
                            double coeff = inv_std / (double)C;
                            for (size_t c = 0; c < C; ++c) {
                                double xh = (row[c] - mean) * inv_std;
                                double dxh = dr[c] * b->data_f64[c];
                                a->grad_f64[r * C + c] += coeff * ((double)C * dxh - sum_dxhat - xh * sum_dxhat_xhat);
                            }
                        }
                    }
                } else if (n->op == L001_TOP_EMBEDDING) {
                    if (a && a->requires_grad && n->indices) {
                        size_t T = n->rows, D = n->cols;
                        for (size_t t = 0; t < T; ++t) {
                            size_t row_idx = n->indices[t];
                            for (size_t d = 0; d < D; ++d)
                                a->grad_f64[row_idx * D + d] += dout[t * D + d];
                        }
                    }
                } else if (n->op == L001_TOP_RESHAPE) {
                    if (a && a->requires_grad) {
                        for (size_t i = 0; i < n->count; ++i) a->grad_f64[i] += dout[i];
                    }
                } else if (n->op == L001_TOP_SLICE_COLS) {
                    if (a && a->requires_grad) {
                        size_t R = a->rows, C = a->cols, W = n->cols, S = n->slice_start;
                        for (size_t r = 0; r < R; ++r)
                            for (size_t c = 0; c < W; ++c)
                                a->grad_f64[r * C + S + c] += dout[r * W + c];
                    }
                } else if (n->op == L001_TOP_CONCAT_COLS) {
                    size_t R = n->rows, C1 = a->cols, C2 = b->cols, C = n->cols;
                    if (a && a->requires_grad) {
                        for (size_t r = 0; r < R; ++r)
                            for (size_t c = 0; c < C1; ++c)
                                a->grad_f64[r * C1 + c] += dout[r * C + c];
                    }
                    if (b && b->requires_grad) {
                        for (size_t r = 0; r < R; ++r)
)C",
R"C(                            for (size_t c = 0; c < C2; ++c)
                                b->grad_f64[r * C2 + c] += dout[r * C + C1 + c];
                    }
                }
            } else {
                const float *dout = n->grad_f32;
                if (n->op == L001_TOP_ADD) {
                    if (a && a->requires_grad) for (size_t i = 0; i < n->count; ++i) a->grad_f32[i] += dout[i];
                    if (b && b->requires_grad) for (size_t i = 0; i < n->count; ++i) b->grad_f32[i] += dout[i];
                } else if (n->op == L001_TOP_SUB) {
                    if (a && a->requires_grad) for (size_t i = 0; i < n->count; ++i) a->grad_f32[i] += dout[i];
                    if (b && b->requires_grad) for (size_t i = 0; i < n->count; ++i) b->grad_f32[i] -= dout[i];
                } else if (n->op == L001_TOP_MUL) {
                    if (a && a->requires_grad) for (size_t i = 0; i < n->count; ++i) a->grad_f32[i] += dout[i] * b->data_f32[i];
                    if (b && b->requires_grad) for (size_t i = 0; i < n->count; ++i) b->grad_f32[i] += dout[i] * a->data_f32[i];
                } else if (n->op == L001_TOP_MATMUL) {
                    size_t M = a->rows, K = a->cols, N = b->cols;
                    const l001_tensor_ops *ops = l001_tensor_backend_ops();
                    if (a && a->requires_grad) ops->matmul_grad_a_f32(M, K, N, dout, b->data_f32, a->grad_f32);
                    if (b && b->requires_grad) ops->matmul_grad_b_f32(M, K, N, a->data_f32, dout, b->grad_f32);
                } else if (n->op == L001_TOP_ADD_BIAS) {
                    if (a && a->requires_grad) for (size_t i = 0; i < n->count; ++i) a->grad_f32[i] += dout[i];
                    if (b && b->requires_grad) {
                        for (size_t r = 0; r < n->rows; ++r)
                            for (size_t c = 0; c < n->cols; ++c)
                                b->grad_f32[c] += dout[r * n->cols + c];
                    }
                } else if (n->op == L001_TOP_SCALE) {
                    float s = (float)n->scalar_arg;
                    if (a && a->requires_grad) for (size_t i = 0; i < n->count; ++i) a->grad_f32[i] += dout[i] * s;
                } else if (n->op == L001_TOP_TANH) {
                    if (a && a->requires_grad) {
                        for (size_t i = 0; i < n->count; ++i) {
                            float t = n->data_f32[i];
                            a->grad_f32[i] += dout[i] * (1.0f - t * t);
                        }
                    }
                } else if (n->op == L001_TOP_RELU) {
                    if (a && a->requires_grad) {
                        for (size_t i = 0; i < n->count; ++i)
                            if (a->data_f32[i] > 0.0f) a->grad_f32[i] += dout[i];
                    }
                } else if (n->op == L001_TOP_SUM) {
                    if (a && a->requires_grad) for (size_t i = 0; i < a->count; ++i) a->grad_f32[i] += dout[0];
                } else if (n->op == L001_TOP_MEAN) {
                    if (a && a->requires_grad) {
                        float g = dout[0] / (float)a->count;
                        for (size_t i = 0; i < a->count; ++i) a->grad_f32[i] += g;
                    }
                } else if (n->op == L001_TOP_MSE_LOSS) {
                    float scale = dout[0] * (2.0f / (float)a->count);
                    for (size_t i = 0; i < a->count; ++i) {
                        float diff = a->data_f32[i] - b->data_f32[i];
                        if (a && a->requires_grad) a->grad_f32[i] += scale * diff;
                        if (b && b->requires_grad) b->grad_f32[i] -= scale * diff;
                    }
                } else if (n->op == L001_TOP_SOFTMAX_CE_LOSS) {
                    size_t B = a->rows, C = a->cols;
                    float inv_b = dout[0] / (float)B;
                    for (size_t r = 0; r < B; ++r) {
                        const float *row = a->data_f32 + r * C;
                        const float *tgt = b->data_f32 + r * C;
                        float mx = row[0];
                        for (size_t c = 1; c < C; ++c) if (row[c] > mx) mx = row[c];
                        float sum_exp = 0.0f, tgt_sum = 0.0f;
                        for (size_t c = 0; c < C; ++c) { sum_exp += expf(row[c] - mx); tgt_sum += tgt[c]; }
                        float log_shifted_sum = logf(sum_exp);
                        for (size_t c = 0; c < C; ++c) {
                            float log_p = (row[c] - mx) - log_shifted_sum;
                            float p = expf(log_p);
                            if (a && a->requires_grad) a->grad_f32[r * C + c] += inv_b * (p * tgt_sum - tgt[c]);
                            if (b && b->requires_grad) b->grad_f32[r * C + c] += -inv_b * log_p;
                        }
                    }
                } else if (n->op == L001_TOP_TRANSPOSE) {
                    if (a && a->requires_grad) {
                        size_t R = a->rows, C = a->cols;
                        for (size_t r = 0; r < R; ++r)
                            for (size_t c = 0; c < C; ++c)
                                a->grad_f32[r * C + c] += dout[c * R + r];
                    }
                } else if (n->op == L001_TOP_SOFTMAX) {
                    if (a && a->requires_grad) {
                        size_t R = n->rows, C = n->cols;
                        for (size_t r = 0; r < R; ++r) {
                            const float *p = n->data_f32 + r * C;
                            const float *dr = dout + r * C;
                            float dot = 0.0f;
                            for (size_t c = 0; c < C; ++c) dot += dr[c] * p[c];
                            for (size_t c = 0; c < C; ++c) a->grad_f32[r * C + c] += p[c] * (dr[c] - dot);
                        }
                    }
                } else if (n->op == L001_TOP_GELU) {
                    if (a && a->requires_grad) {
                        const float k = 0.7978845608f;
                        const float gc = 0.044715f;
                        for (size_t i = 0; i < n->count; ++i) {
                            float x = a->data_f32[i];
                            float x2 = x * x;
                            float u = k * (x + gc * x2 * x);
                            float t = tanhf(u);
                            float du = k * (1.0f + 3.0f * gc * x2);
                            float dy = 0.5f * (1.0f + t) + 0.5f * x * (1.0f - t * t) * du;
                            a->grad_f32[i] += dout[i] * dy;
                        }
                    }
                } else if (n->op == L001_TOP_LAYER_NORM) {
                    size_t R = a->rows, C = a->cols;
                    for (size_t r = 0; r < R; ++r) {
                        const float *row = a->data_f32 + r * C;
                        const float *dr = dout + r * C;
                        l001_f32_row_stats stats = l001_layer_norm_stats_f32(row, C, n->scalar_arg);
                        double sum_dxhat = 0.0, sum_dxhat_xhat = 0.0;
                        for (size_t c = 0; c < C; ++c) {
                            double xh = ((double)row[c] - stats.mean) * stats.inv_std;
                            double dxh = (double)dr[c] * b->data_f32[c];
                            sum_dxhat += dxh;
                            sum_dxhat_xhat += dxh * xh;
                            if (b && b->requires_grad) b->grad_f32[c] += (float)((double)dr[c] * xh);
                            if (aux && aux->requires_grad) aux->grad_f32[c] += dr[c];
                        }
                        if (a && a->requires_grad) {
                            double coeff = stats.inv_std / (double)C;
                            for (size_t c = 0; c < C; ++c) {
                                double xh = ((double)row[c] - stats.mean) * stats.inv_std;
                                double dxh = (double)dr[c] * b->data_f32[c];
                                a->grad_f32[r * C + c] += (float)(coeff * ((double)C * dxh - sum_dxhat - xh * sum_dxhat_xhat));
                            }
                        }
                    }
                } else if (n->op == L001_TOP_EMBEDDING) {
                    if (a && a->requires_grad && n->indices) {
                        size_t T = n->rows, D = n->cols;
                        for (size_t t = 0; t < T; ++t) {
                            size_t row_idx = n->indices[t];
                            for (size_t d = 0; d < D; ++d)
                                a->grad_f32[row_idx * D + d] += dout[t * D + d];
                        }
                    }
                } else if (n->op == L001_TOP_RESHAPE) {
                    if (a && a->requires_grad) {
                        for (size_t i = 0; i < n->count; ++i) a->grad_f32[i] += dout[i];
                    }
                } else if (n->op == L001_TOP_SLICE_COLS) {
                    if (a && a->requires_grad) {
                        size_t R = a->rows, C = a->cols, W = n->cols, S = n->slice_start;
                        for (size_t r = 0; r < R; ++r)
                            for (size_t c = 0; c < W; ++c)
                                a->grad_f32[r * C + S + c] += dout[r * W + c];
                    }
                } else if (n->op == L001_TOP_CONCAT_COLS) {
                    size_t R = n->rows, C1 = a->cols, C2 = b->cols, C = n->cols;
                    if (a && a->requires_grad) {
                        for (size_t r = 0; r < R; ++r)
                            for (size_t c = 0; c < C1; ++c)
                                a->grad_f32[r * C1 + c] += dout[r * C + c];
                    }
                    if (b && b->requires_grad) {
                        for (size_t r = 0; r < R; ++r)
)C",
R"C(                            for (size_t c = 0; c < C2; ++c)
                                b->grad_f32[r * C2 + c] += dout[r * C + C1 + c];
                    }
                }
            }
        }
    }
    free(dfs);
    free(visited);
    free(topo);
    return status;
}

static void l001_tensor_zero_grad(l001_tensor *t) {
    if (!t || !t->node) return;
#if defined(L001_TENSOR_BACKEND_CUDA)
    if (t->node->device_kind == L001_TENSOR_DEV_GPU) {
        if (t->node->device_grad) {
            size_t es = t->node->dtype == L001_TENSOR_DTYPE_F64 ? sizeof(double) : sizeof(float);
            (void)l001_cuda_zero_buffer(t->node->device_grad, t->node->count * es);
        }
        return;
    }
#endif
    if (t->node->grad_f64) memset(t->node->grad_f64, 0, t->node->count * sizeof(double));
    if (t->node->grad_f32) memset(t->node->grad_f32, 0, t->node->count * sizeof(float));
}

static int l001_tensor_sgd_step(l001_tensor *t, double lr) {
    if (!t || !t->node || t->node->op != L001_TOP_LEAF || !t->node->requires_grad)
        return L001_TENSOR_ERR_INVALID_OP;
    if (t->node->device_kind == L001_TENSOR_DEV_GPU) {
        if (!t->node->device_grad) return -1;
        if (t->node->data_version == UINT64_MAX) return L001_TENSOR_ERR_INVALID_OP;
        ++t->node->data_version;
#if defined(L001_TENSOR_BACKEND_CUDA)
        return l001_tensor_gpu_sgd_step(t->node, lr);
#else
        return L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
#endif
    }
    if (!t->node->grad_f64 && !t->node->grad_f32) return -1;
    if (t->node->data_version == UINT64_MAX) return L001_TENSOR_ERR_INVALID_OP;
    ++t->node->data_version;
    if (t->node->dtype == L001_TENSOR_DTYPE_F64) {
        for (size_t i = 0; i < t->node->count; ++i)
            t->node->data_f64[i] -= lr * t->node->grad_f64[i];
    } else {
        float flr = (float)lr;
        for (size_t i = 0; i < t->node->count; ++i)
            t->node->data_f32[i] -= flr * t->node->grad_f32[i];
    }
    return -1;
}

static int l001_tensor_adamw_step(l001_tensor *p_in, l001_tensor *m_in, l001_tensor *v_in,
                                  double lr, double beta1, double beta2, double eps,
                                  double weight_decay, size_t step) {
    if (!p_in || !m_in || !v_in || !p_in->node || !m_in->node || !v_in->node)
        return L001_TENSOR_ERR_INVALID_OP;
    l001_tensor_node *p = p_in->node;
    l001_tensor_node *mn = m_in->node;
    l001_tensor_node *vn = v_in->node;
    if (p->op != L001_TOP_LEAF || !p->requires_grad ||
        mn->op != L001_TOP_LEAF || vn->op != L001_TOP_LEAF)
        return L001_TENSOR_ERR_INVALID_OP;
    if (p == mn || p == vn || mn == vn) return L001_TENSOR_ERR_INVALID_OP;
    if (p->device_kind != mn->device_kind || p->device_kind != vn->device_kind)
        return L001_TENSOR_ERR_DEVICE_MISMATCH;
    if (p->dtype != mn->dtype || p->dtype != vn->dtype) return L001_TENSOR_ERR_DTYPE_MISMATCH;
    if (p->rows != mn->rows || p->cols != mn->cols || p->rows != vn->rows || p->cols != vn->cols)
        return L001_TENSOR_ERR_SHAPE_MISMATCH;
    if (step == 0 || !isfinite(lr) || lr < 0.0 ||
        !isfinite(beta1) || beta1 < 0.0 || beta1 >= 1.0 ||
        !isfinite(beta2) || beta2 < 0.0 || beta2 >= 1.0 ||
        !isfinite(eps) || eps <= 0.0 ||
        !isfinite(weight_decay) || weight_decay < 0.0)
        return L001_TENSOR_ERR_INVALID_OP;
    double bc1 = 1.0 - pow(beta1, (double)step);
    double bc2 = 1.0 - pow(beta2, (double)step);
    if (!(isfinite(bc1) && bc1 > 0.0 && isfinite(bc2) && bc2 > 0.0))
        return L001_TENSOR_ERR_INVALID_OP;
    if (p->data_version == UINT64_MAX || mn->data_version == UINT64_MAX || vn->data_version == UINT64_MAX)
        return L001_TENSOR_ERR_INVALID_OP;
    ++p->data_version;
    ++mn->data_version;
    ++vn->data_version;
    double decay = 1.0 - lr * weight_decay;
    if (p->device_kind == L001_TENSOR_DEV_GPU) {
#if defined(L001_TENSOR_BACKEND_CUDA)
        return l001_tensor_gpu_adamw_step(p, mn, vn, lr, beta1, beta2, bc1, bc2, eps, decay);
#else
        return L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
#endif
    }
    if (p->dtype == L001_TENSOR_DTYPE_F64) {
        for (size_t i = 0; i < p->count; ++i) {
            double g = p->grad_f64 ? p->grad_f64[i] : 0.0;
            double mi = beta1 * mn->data_f64[i] + (1.0 - beta1) * g;
            double vi = beta2 * vn->data_f64[i] + (1.0 - beta2) * g * g;
            mn->data_f64[i] = mi;
            vn->data_f64[i] = vi;
            double mhat = mi / bc1;
            double vhat = vi / bc2;
            p->data_f64[i] = p->data_f64[i] * decay - lr * (mhat / (sqrt(vhat) + eps));
        }
    } else {
        for (size_t i = 0; i < p->count; ++i) {
            double g = p->grad_f32 ? (double)p->grad_f32[i] : 0.0;
            double mi = beta1 * (double)mn->data_f32[i] + (1.0 - beta1) * g;
            double vi = beta2 * (double)vn->data_f32[i] + (1.0 - beta2) * g * g;
            mn->data_f32[i] = (float)mi;
            vn->data_f32[i] = (float)vi;
            double mhat = mi / bc1;
            double vhat = vi / bc2;
            p->data_f32[i] = (float)((double)p->data_f32[i] * decay - lr * (mhat / (sqrt(vhat) + eps)));
        }
    }
    return -1;
}

static int l001_tensor_grad_norm(const l001_tensor *t, double *out) {
    *out = 0.0;
    if (!t || !t->node || !t->node->requires_grad) return L001_TENSOR_ERR_NO_GRAD;
    l001_tensor_node *n = t->node;
    if (n->device_kind == L001_TENSOR_DEV_GPU) {
#if defined(L001_TENSOR_BACKEND_CUDA)
        return l001_tensor_gpu_grad_norm(n, out);
#else
        return L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
#endif
    }
    if (!n->grad_f64 && !n->grad_f32) return -1;
    /* Accumulate sum((g/scale)^2) and round into the input magnitude only
       once. This also preserves norms of vectors of subnormal components. */
    double scale = 0.0, sum_squares = 1.0;
    for (size_t i = 0; i < n->count; ++i) {
        double value = fabs(n->grad_f64 ? n->grad_f64[i] : (double)n->grad_f32[i]);
        if (!isfinite(value)) { *out = value; return -1; }
        if (value > scale) {
            double ratio = scale / value;
            sum_squares = 1.0 + sum_squares * ratio * ratio;
            scale = value;
        } else if (value > 0.0) {
            double ratio = value / scale;
            sum_squares += ratio * ratio;
        }
    }
    *out = scale * sqrt(sum_squares);
    return -1;
}

static int l001_tensor_clip_grad_norm(l001_tensor *t, double max_norm, double *out) {
    *out = 0.0;
    if (!t || !t->node || !t->node->requires_grad) return L001_TENSOR_ERR_NO_GRAD;
    if (!(isfinite(max_norm) && max_norm > 0.0)) return L001_TENSOR_ERR_INVALID_OP;
    double norm = 0.0;
    int err = l001_tensor_grad_norm(t, &norm);
    if (err >= 0) return err;
    if (!isfinite(norm)) return L001_TENSOR_ERR_INVALID_OP;
    *out = norm;
    if (norm > max_norm) {
        l001_tensor_node *n = t->node;
        if (n->device_kind == L001_TENSOR_DEV_GPU) {
#if defined(L001_TENSOR_BACKEND_CUDA)
            return l001_tensor_gpu_scale_grad(n, max_norm / norm);
#else
            return L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
#endif
        }
        /* Separate the exponent so max_norm/norm cannot underflow before
           scaling a large component, even for a subnormal clipping limit. */
        int max_exp, norm_exp;
        double ratio = frexp(max_norm, &max_exp) / frexp(norm, &norm_exp);
        for (size_t i = 0; i < n->count; ++i) {
            double g = n->grad_f64 ? n->grad_f64[i] : (double)n->grad_f32[i];
            int g_exp;
            double fraction = frexp(g, &g_exp);
            double clipped = scalbn(fraction * ratio, g_exp + max_exp - norm_exp);
            if (n->grad_f64) n->grad_f64[i] = clipped;
            else n->grad_f32[i] = (float)clipped;
        }
    }
    return -1;
}

static int l001_tensor_argmax_row(const l001_tensor *t, size_t row, size_t *out) {
    *out = 0;
    if (!t || !t->node || row >= t->node->rows) return L001_TENSOR_ERR_INVALID_SHAPE;
    if (t->node->device_kind != L001_TENSOR_DEV_CPU) return L001_TENSOR_ERR_DEVICE_MISMATCH;
    size_t C = t->node->cols;
    size_t best = 0;
    if (t->node->dtype == L001_TENSOR_DTYPE_F64) {
        const double *r = t->node->data_f64 + row * C;
        for (size_t c = 1; c < C; ++c) if (r[c] > r[best]) best = c;
    } else {
        const float *r = t->node->data_f32 + row * C;
        for (size_t c = 1; c < C; ++c) if (r[c] > r[best]) best = c;
    }
    *out = best;
    return -1;
}
)C"
});

} // namespace l001
