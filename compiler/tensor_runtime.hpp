// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

namespace l001 {

inline constexpr const char* kL001TensorRuntimeC17 = R"C(
enum {
    L001_TENSOR_DTYPE_F64 = 0,
    L001_TENSOR_DTYPE_F32 = 1
};
enum {
    L001_TENSOR_ERR_SHAPE_MISMATCH = 0,
    L001_TENSOR_ERR_DTYPE_MISMATCH = 1,
    L001_TENSOR_ERR_INVALID_SHAPE = 2,
    L001_TENSOR_ERR_INVALID_OP = 3,
    L001_TENSOR_ERR_OOM = 4,
    L001_TENSOR_ERR_NO_GRAD = 5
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
    L001_TOP_SOFTMAX_CE_LOSS = 12
};

typedef struct l001_tensor_node l001_tensor_node;
struct l001_tensor_node {
    uint64_t refs;
    uint8_t dtype;
    uint8_t requires_grad;
    uint8_t op;
    size_t rows;
    size_t cols;
    size_t count;
    double *data_f64;
    double *grad_f64;
    float *data_f32;
    float *grad_f32;
    l001_tensor_node *lhs;
    l001_tensor_node *rhs;
    double scalar_arg;
};

typedef struct {
    l001_tensor_node *node;
} l001_tensor;
_Static_assert(sizeof(l001_tensor) == 8 && _Alignof(l001_tensor) == 8, "L001 Tensor layout mismatch");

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
        free(n->data_f64);
        free(n->grad_f64);
        free(n->data_f32);
        free(n->grad_f32);
#ifdef L001_TEST_RESOURCE_TRACE
        fprintf(stderr, "resource_drop:tensor\n");
#endif
        free(n);
        if (a || b) {
            size_t need = sp + (a ? 1U : 0U) + (b ? 1U : 0U);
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
        }
    }
    if (stack != inline_stack) free(stack);
}

static int l001_tensor_alloc(size_t rows, size_t cols, uint8_t dtype, uint8_t requires_grad,
                             uint8_t op, l001_tensor_node *lhs, l001_tensor_node *rhs,
                             double scalar_arg, l001_tensor_node **out) {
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
        if (lhs) { l001_tensor_retain(lhs); node->lhs = lhs; }
        if (rhs) { l001_tensor_retain(rhs); node->rhs = rhs; }
    }
    *out = node;
    return -1;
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
                                L001_TOP_LEAF, NULL, NULL, 0.0, &node);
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
    if (a->dtype != b->dtype) return L001_TENSOR_ERR_DTYPE_MISMATCH;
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
        if (a->dtype == L001_TENSOR_DTYPE_F64) {
            for (size_t m = 0; m < M; ++m) {
                for (size_t k = 0; k < K; ++k) {
                    double av = a->data_f64[m * K + k];
                    for (size_t n = 0; n < N; ++n)
                        node->data_f64[m * N + n] += av * b->data_f64[k * N + n];
                }
            }
        } else {
            for (size_t m = 0; m < M; ++m) {
                for (size_t k = 0; k < K; ++k) {
                    float av = a->data_f32[m * K + k];
                    for (size_t n = 0; n < N; ++n)
                        node->data_f32[m * N + n] += av * b->data_f32[k * N + n];
                }
            }
        }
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
                double log_z = mx + log(sum_exp);
                for (size_t c = 0; c < C; ++c) total -= tgt[c] * (row[c] - log_z);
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
                float log_z = mx + logf(sum_exp);
                for (size_t c = 0; c < C; ++c) total -= tgt[c] * (row[c] - log_z);
            }
            node->data_f32[0] = total / (float)B;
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
    size_t rows = (op == L001_TOP_SUM || op == L001_TOP_MEAN) ? 1U : a->rows;
    size_t cols = (op == L001_TOP_SUM || op == L001_TOP_MEAN) ? 1U : a->cols;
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
        }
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
        if (dfs_len + 3 > dfs_cap) {
            dfs_cap = (dfs_len + 3) * 2;
            l001_dfs_frame *g = (l001_dfs_frame *)realloc(dfs, dfs_cap * sizeof(l001_dfs_frame));
            if (!g) { status = L001_TENSOR_ERR_OOM; break; }
            dfs = g;
        }
        dfs[dfs_len++] = (l001_dfs_frame){cur.node, 1};
        if (cur.node->rhs && cur.node->rhs->requires_grad) dfs[dfs_len++] = (l001_dfs_frame){cur.node->rhs, 0};
        if (cur.node->lhs && cur.node->lhs->requires_grad) dfs[dfs_len++] = (l001_dfs_frame){cur.node->lhs, 0};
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
        if (root->dtype == L001_TENSOR_DTYPE_F64) root->grad_f64[0] = 1.0;
        else root->grad_f32[0] = 1.0f;
        for (size_t idx = topo_len; idx > 0; --idx) {
            l001_tensor_node *n = topo[idx - 1];
            l001_tensor_node *a = n->lhs;
            l001_tensor_node *b = n->rhs;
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
                    if (a && a->requires_grad) {
                        for (size_t m = 0; m < M; ++m)
                            for (size_t k = 0; k < K; ++k) {
                                double sum = 0.0;
                                for (size_t j = 0; j < N; ++j) sum += dout[m * N + j] * b->data_f64[k * N + j];
                                a->grad_f64[m * K + k] += sum;
                            }
                    }
                    if (b && b->requires_grad) {
                        for (size_t m = 0; m < M; ++m)
                            for (size_t k = 0; k < K; ++k) {
                                double av = a->data_f64[m * K + k];
                                for (size_t j = 0; j < N; ++j) b->grad_f64[k * N + j] += av * dout[m * N + j];
                            }
                    }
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
                        double log_z = mx + log(sum_exp);
                        for (size_t c = 0; c < C; ++c) {
                            double log_p = row[c] - log_z;
                            double p = exp(log_p);
                            if (a && a->requires_grad) a->grad_f64[r * C + c] += inv_b * (p * tgt_sum - tgt[c]);
                            if (b && b->requires_grad) b->grad_f64[r * C + c] += -inv_b * log_p;
                        }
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
                    if (a && a->requires_grad) {
                        for (size_t m = 0; m < M; ++m)
                            for (size_t k = 0; k < K; ++k) {
                                float sum = 0.0f;
                                for (size_t j = 0; j < N; ++j) sum += dout[m * N + j] * b->data_f32[k * N + j];
                                a->grad_f32[m * K + k] += sum;
                            }
                    }
                    if (b && b->requires_grad) {
                        for (size_t m = 0; m < M; ++m)
                            for (size_t k = 0; k < K; ++k) {
                                float av = a->data_f32[m * K + k];
                                for (size_t j = 0; j < N; ++j) b->grad_f32[k * N + j] += av * dout[m * N + j];
                            }
                    }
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
                        float log_z = mx + logf(sum_exp);
                        for (size_t c = 0; c < C; ++c) {
                            float log_p = row[c] - log_z;
                            float p = expf(log_p);
                            if (a && a->requires_grad) a->grad_f32[r * C + c] += inv_b * (p * tgt_sum - tgt[c]);
                            if (b && b->requires_grad) b->grad_f32[r * C + c] += -inv_b * log_p;
                        }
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
    if (t->node->grad_f64) memset(t->node->grad_f64, 0, t->node->count * sizeof(double));
    if (t->node->grad_f32) memset(t->node->grad_f32, 0, t->node->count * sizeof(float));
}

static int l001_tensor_sgd_step(l001_tensor *t, double lr) {
    if (!t || !t->node || t->node->op != L001_TOP_LEAF || !t->node->requires_grad)
        return L001_TENSOR_ERR_INVALID_OP;
    if (t->node->dtype == L001_TENSOR_DTYPE_F64) {
        if (!t->node->grad_f64) return -1;
        for (size_t i = 0; i < t->node->count; ++i)
            t->node->data_f64[i] -= lr * t->node->grad_f64[i];
    } else {
        if (!t->node->grad_f32) return -1;
        float flr = (float)lr;
        for (size_t i = 0; i < t->node->count; ++i)
            t->node->data_f32[i] -= flr * t->node->grad_f32[i];
    }
    return -1;
}

static int l001_tensor_argmax_row(const l001_tensor *t, size_t row, size_t *out) {
    *out = 0;
    if (!t || !t->node || row >= t->node->rows) return L001_TENSOR_ERR_INVALID_SHAPE;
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
)C";

} // namespace l001
