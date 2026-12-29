// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.
#pragma once

#include <array>

namespace l001 {

// M07b Opt-In GPU Tensor Backend (CUDA Driver API + Embedded PTX, ADR 0075).
// Split into <8 KB chunks so every C++ and generated C string literal stays
// well below MSVC's 16 KB C2026 limit. Compiled only when L001_TENSOR_BACKEND_CUDA
// is defined; CPU/SIMD/BLAS builds emit thin zero-overhead stubs only.
inline constexpr auto kL001TensorGpuRuntimeC17Parts = std::to_array<const char*>({
R"C(
#if defined(L001_TENSOR_BACKEND_CUDA)
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
typedef HMODULE l001_cuda_lib_t;
static l001_cuda_lib_t l001_cuda_dlopen(void) { return LoadLibraryA("nvcuda.dll"); }
static void *l001_cuda_dlsym(l001_cuda_lib_t lib, const char *sym) {
    return (void *)GetProcAddress(lib, sym);
}
#else
#include <dlfcn.h>
typedef void *l001_cuda_lib_t;
static l001_cuda_lib_t l001_cuda_dlopen(void) {
    void *h = dlopen("libcuda.so.1", RTLD_LAZY);
    if (!h) h = dlopen("/usr/lib/wsl/lib/libcuda.so.1", RTLD_LAZY);
    return h;
}
static void *l001_cuda_dlsym(l001_cuda_lib_t lib, const char *sym) {
    return dlsym(lib, sym);
}
#endif

typedef int l001_cu_result;
typedef int l001_cu_device;
typedef void *l001_cu_context;
typedef void *l001_cu_module;
typedef void *l001_cu_function;
typedef uint64_t l001_cu_devptr;

typedef struct {
    const char *name;
    int (*is_available)(void);
    int (*alloc_bytes)(size_t bytes, uint64_t *out_ptr);
    void (*free_buffer)(uint64_t ptr, size_t bytes);
    int (*copy_h2d)(uint64_t dst, const void *src, size_t bytes);
    int (*copy_d2h)(void *dst, uint64_t src, size_t bytes);
    int (*copy_d2d)(uint64_t dst, uint64_t src, size_t bytes);
    int (*zero_buffer)(uint64_t ptr, size_t bytes);
    int (*sync)(void);
} l001_tensor_device_ops;

enum {
    L001_CK_MATMUL_F64 = 0, L001_CK_MATMUL_F32,
    L001_CK_MATMUL_GA_F64, L001_CK_MATMUL_GA_F32,
    L001_CK_MATMUL_GB_F64, L001_CK_MATMUL_GB_F32,
    L001_CK_EWISE_F64, L001_CK_EWISE_F32,
    L001_CK_ADD_BIAS_F64, L001_CK_ADD_BIAS_F32,
    L001_CK_UNARY_F64, L001_CK_UNARY_F32,
    L001_CK_TRANSPOSE_F64, L001_CK_TRANSPOSE_F32,
    L001_CK_SLICE_F64, L001_CK_SLICE_F32,
    L001_CK_CONCAT_F64, L001_CK_CONCAT_F32,
    L001_CK_EMBED_F64, L001_CK_EMBED_F32,
    L001_CK_SOFTMAX_F64, L001_CK_SOFTMAX_F32,
    L001_CK_LN_F64, L001_CK_LN_F32,
    L001_CK_REDUCE_F64, L001_CK_REDUCE_F32,
    L001_CK_CE_F64, L001_CK_CE_F32,
    L001_CK_AXPY_F64, L001_CK_AXPY_F32,
    L001_CK_MUL_BWD_F64, L001_CK_MUL_BWD_F32,
    L001_CK_ADD_BIAS_BWD_F64, L001_CK_ADD_BIAS_BWD_F32,
    L001_CK_UNARY_BWD_F64, L001_CK_UNARY_BWD_F32,
    L001_CK_BCAST_ADD_F64, L001_CK_BCAST_ADD_F32,
    L001_CK_MSE_BWD_F64, L001_CK_MSE_BWD_F32,
    L001_CK_CE_BWD_F64, L001_CK_CE_BWD_F32,
    L001_CK_TRANSPOSE_BWD_F64, L001_CK_TRANSPOSE_BWD_F32,
    L001_CK_SOFTMAX_BWD_F64, L001_CK_SOFTMAX_BWD_F32,
    L001_CK_LN_BWD_F64, L001_CK_LN_BWD_F32,
    L001_CK_EMBED_BWD_F64, L001_CK_EMBED_BWD_F32,
    L001_CK_SLICE_BWD_F64, L001_CK_SLICE_BWD_F32,
    L001_CK_CONCAT_BWD_F64, L001_CK_CONCAT_BWD_F32,
    L001_CK_ADAMW_F64, L001_CK_ADAMW_F32,
    L001_CK_GNORM_F64, L001_CK_GNORM_F32,
    L001_CK_SCALE_IP_F64, L001_CK_SCALE_IP_F32,
    L001_CK_COUNT
};

static const char *const l001_cuda_kernel_names[L001_CK_COUNT] = {
    "k_matmul_f64", "k_matmul_f32",
    "k_matmul_ga_f64", "k_matmul_ga_f32",
    "k_matmul_gb_f64", "k_matmul_gb_f32",
    "k_ewise_f64", "k_ewise_f32",
    "k_add_bias_f64", "k_add_bias_f32",
    "k_unary_f64", "k_unary_f32",
    "k_transpose_f64", "k_transpose_f32",
    "k_slice_f64", "k_slice_f32",
    "k_concat_f64", "k_concat_f32",
    "k_embed_f64", "k_embed_f32",
    "k_softmax_f64", "k_softmax_f32",
    "k_ln_f64", "k_ln_f32",
    "k_reduce_f64", "k_reduce_f32",
    "k_ce_f64", "k_ce_f32",
    "k_axpy_f64", "k_axpy_f32",
    "k_mul_bwd_f64", "k_mul_bwd_f32",
    "k_add_bias_bwd_f64", "k_add_bias_bwd_f32",
    "k_unary_bwd_f64", "k_unary_bwd_f32",
    "k_bcast_add_f64", "k_bcast_add_f32",
    "k_mse_bwd_f64", "k_mse_bwd_f32",
    "k_ce_bwd_f64", "k_ce_bwd_f32",
    "k_transpose_bwd_f64", "k_transpose_bwd_f32",
    "k_softmax_bwd_f64", "k_softmax_bwd_f32",
    "k_ln_bwd_f64", "k_ln_bwd_f32",
    "k_embed_bwd_f64", "k_embed_bwd_f32",
    "k_slice_bwd_f64", "k_slice_bwd_f32",
    "k_concat_bwd_f64", "k_concat_bwd_f32",
    "k_adamw_f64", "k_adamw_f32",
    "k_gnorm_f64", "k_gnorm_f32",
    "k_scale_ip_f64", "k_scale_ip_f32"
};

typedef struct {
    int initialized;
    int available;
    l001_cuda_lib_t lib;
    l001_cu_context ctx;
    l001_cu_module mod;
    l001_cu_function fn[L001_CK_COUNT];
    l001_cu_result (*cuInit)(unsigned int);
    l001_cu_result (*cuDeviceGetCount)(int *);
    l001_cu_result (*cuDeviceGet)(l001_cu_device *, int);
    l001_cu_result (*cuCtxCreate)(l001_cu_context *, unsigned int, l001_cu_device);
    l001_cu_result (*cuCtxDestroy)(l001_cu_context);
    l001_cu_result (*cuCtxSynchronize)(void);
    l001_cu_result (*cuMemAlloc)(l001_cu_devptr *, size_t);
    l001_cu_result (*cuMemFree)(l001_cu_devptr);
    l001_cu_result (*cuMemsetD8)(l001_cu_devptr, unsigned char, size_t);
    l001_cu_result (*cuMemcpyHtoD)(l001_cu_devptr, const void *, size_t);
    l001_cu_result (*cuMemcpyDtoH)(void *, l001_cu_devptr, size_t);
    l001_cu_result (*cuMemcpyDtoD)(l001_cu_devptr, l001_cu_devptr, size_t);
    l001_cu_result (*cuModuleLoadData)(l001_cu_module *, const void *);
    l001_cu_result (*cuModuleUnload)(l001_cu_module);
    l001_cu_result (*cuModuleGetFunction)(l001_cu_function *, l001_cu_module, const char *);
    l001_cu_result (*cuLaunchKernel)(l001_cu_function, unsigned, unsigned, unsigned,
                                     unsigned, unsigned, unsigned, unsigned, void *, void **, void **);
} l001_cuda_state;

static l001_cuda_state l001_cuda_g = {0};
)C",
R"C(
static const char l001_ptx_part0[] =
".version 7.0\n"
".target sm_50\n"
".address_size 64\n"
".func (.reg .f64 res) l001_exp_f64(.reg .f64 x) {\n"
"  .reg .pred %p<3>; .reg .f64 %d<6>; .reg .s64 %k, %sh;\n"
"  setp.gt.f64 %p1, x, 0d40862E42FEFA39EF;\n"
"  @%p1 mov.f64 res, 0d7FF0000000000000; @%p1 ret;\n"
"  setp.lt.f64 %p2, x, 0dC086232BDD7ABCD2;\n"
"  @%p2 mov.f64 res, 0d0000000000000000; @%p2 ret;\n"
"  mul.rn.f64 %d1, x, 0d3FF71547652B82FE;\n"
"  cvt.rni.s64.f64 %k, %d1;\n"
"  cvt.rn.f64.s64 %d2, %k;\n"
"  fma.rn.f64 %d3, %d2, 0dBFE62E42FEFA39EF, x;\n"
"  fma.rn.f64 %d3, %d2, 0dBC7ABC9E3B39803F, %d3;\n"
"  mov.f64 %d4, 0d3E21EED8EFF8D898;\n"
"  fma.rn.f64 %d4, %d4, %d3, 0d3E5AE64567F544E4;\n"
"  fma.rn.f64 %d4, %d4, %d3, 0d3E927E4FB7789F5C;\n"
"  fma.rn.f64 %d4, %d4, %d3, 0d3EC71DE3A556C734;\n"
"  fma.rn.f64 %d4, %d4, %d3, 0d3EFA01A01A01A01A;\n"
"  fma.rn.f64 %d4, %d4, %d3, 0d3F2A01A01A01A01A;\n"
"  fma.rn.f64 %d4, %d4, %d3, 0d3F56C16C16C16C17;\n"
"  fma.rn.f64 %d4, %d4, %d3, 0d3F81111111111111;\n"
"  fma.rn.f64 %d4, %d4, %d3, 0d3FA5555555555555;\n"
"  fma.rn.f64 %d4, %d4, %d3, 0d3FC5555555555555;\n"
"  fma.rn.f64 %d4, %d4, %d3, 0d3FE0000000000000;\n"
"  fma.rn.f64 %d4, %d4, %d3, 0d3FF0000000000000;\n"
"  fma.rn.f64 %d4, %d4, %d3, 0d3FF0000000000000;\n"
"  add.s64 %sh, %k, 1023; shl.b64 %sh, %sh, 52; mov.b64 %d5, %sh;\n"
"  mul.rn.f64 res, %d4, %d5; ret;\n"
"}\n"
".func (.reg .f64 res) l001_log_f64(.reg .f64 x) {\n"
"  .reg .pred %p1; .reg .u64 %u<4>; .reg .s64 %k; .reg .f64 %d<8>;\n"
"  mov.b64 %u1, x; shr.u64 %u2, %u1, 52; and.b64 %u2, %u2, 2047; sub.s64 %k, %u2, 1023;\n"
"  and.b64 %u3, %u1, 0x000FFFFFFFFFFFFF; or.b64 %u3, %u3, 0x3FF0000000000000; mov.b64 %d1, %u3;\n"
"  setp.gt.f64 %p1, %d1, 0d3FF6A09E667F3BCD;\n"
"  @%p1 mul.rn.f64 %d1, %d1, 0d3FE0000000000000; @%p1 add.s64 %k, %k, 1;\n"
"  sub.rn.f64 %d2, %d1, 0d3FF0000000000000; add.rn.f64 %d3, %d1, 0d3FF0000000000000;\n"
"  div.rn.f64 %d4, %d2, %d3; mul.rn.f64 %d5, %d4, %d4;\n"
"  mov.f64 %d6, 0d3FB3B13B13B13B14;\n"
"  fma.rn.f64 %d6, %d6, %d5, 0d3FB745D1745D1746;\n"
"  fma.rn.f64 %d6, %d6, %d5, 0d3FBC71C71C71C71C;\n"
"  fma.rn.f64 %d6, %d6, %d5, 0d3FC2492492492492;\n"
"  fma.rn.f64 %d6, %d6, %d5, 0d3FC999999999999A;\n"
"  fma.rn.f64 %d6, %d6, %d5, 0d3FD5555555555555;\n"
"  fma.rn.f64 %d6, %d6, %d5, 0d3FF0000000000000;\n"
"  mul.rn.f64 %d6, %d6, %d4; mul.rn.f64 %d6, %d6, 0d4000000000000000;\n"
"  cvt.rn.f64.s64 %d7, %k; fma.rn.f64 res, %d7, 0d3FE62E42FEFA39EF, %d6; ret;\n"
"}\n"
".func (.reg .f64 res) l001_tanh_f64(.reg .f64 x) {\n"
"  .reg .pred %p<3>; .reg .f64 %d<6>;\n"
"  abs.f64 %d1, x;\n"
"  setp.gt.f64 %p1, %d1, 0d4034000000000000;\n"
"  @%p1 mov.f64 %d4, 0d3FF0000000000000; @%p1 bra SIGN;\n"
"  mul.rn.f64 %d2, %d1, 0dC000000000000000;\n"
"  call.uni (%d3), l001_exp_f64, (%d2);\n"
"  sub.rn.f64 %d4, 0d3FF0000000000000, %d3;\n"
"  add.rn.f64 %d5, 0d3FF0000000000000, %d3;\n"
"  div.rn.f64 %d4, %d4, %d5;\n"
"SIGN:\n"
"  copysign.f64 res, x, %d4; ret;\n"
"}\n"
".visible .entry k_matmul_f64(.param .u64 M, .param .u64 K, .param .u64 N, .param .u64 A, .param .u64 B, .param .u64 C) {\n"
"  .reg .u32 %r<4>; .reg .u64 %m, %n, %k, %pM, %pK, %pN, %pA, %pB, %pC, %off;\n"
"  .reg .f64 %acc, %va, %vb; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %n, %r1;\n"
"  mov.u32 %r1, %ctaid.y; mov.u32 %r2, %ntid.y; mov.u32 %r3, %tid.y; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %m, %r1;\n"
"  ld.param.u64 %pM, [M]; ld.param.u64 %pK, [K]; ld.param.u64 %pN, [N];\n"
"  setp.ge.u64 %p, %m, %pM; @%p bra DONE; setp.ge.u64 %p, %n, %pN; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pC, [C];\n"
"  mov.f64 %acc, 0d0000000000000000; mov.u64 %k, 0;\n"
"L0: setp.ge.u64 %p, %k, %pK; @%p bra ST;\n"
"  mad.lo.u64 %off, %m, %pK, %k; shl.b64 %off, %off, 3; add.u64 %off, %pA, %off; ld.global.f64 %va, [%off];\n"
"  mad.lo.u64 %off, %k, %pN, %n; shl.b64 %off, %off, 3; add.u64 %off, %pB, %off; ld.global.f64 %vb, [%off];\n"
"  fma.rn.f64 %acc, %va, %vb, %acc; add.u64 %k, %k, 1; bra L0;\n"
"ST: mad.lo.u64 %off, %m, %pN, %n; shl.b64 %off, %off, 3; add.u64 %off, %pC, %off; st.global.f64 [%off], %acc;\n"
"DONE: ret;\n"
"}\n"
".visible .entry k_matmul_f32(.param .u64 M, .param .u64 K, .param .u64 N, .param .u64 A, .param .u64 B, .param .u64 C) {\n"
"  .reg .u32 %r<4>; .reg .u64 %m, %n, %k, %pM, %pK, %pN, %pA, %pB, %pC, %off;\n"
"  .reg .f32 %acc, %va, %vb; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %n, %r1;\n"
"  mov.u32 %r1, %ctaid.y; mov.u32 %r2, %ntid.y; mov.u32 %r3, %tid.y; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %m, %r1;\n"
"  ld.param.u64 %pM, [M]; ld.param.u64 %pK, [K]; ld.param.u64 %pN, [N];\n"
"  setp.ge.u64 %p, %m, %pM; @%p bra DONE; setp.ge.u64 %p, %n, %pN; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pC, [C];\n"
"  mov.f32 %acc, 0f00000000; mov.u64 %k, 0;\n"
"L0: setp.ge.u64 %p, %k, %pK; @%p bra ST;\n"
"  mad.lo.u64 %off, %m, %pK, %k; shl.b64 %off, %off, 2; add.u64 %off, %pA, %off; ld.global.f32 %va, [%off];\n"
"  mad.lo.u64 %off, %k, %pN, %n; shl.b64 %off, %off, 2; add.u64 %off, %pB, %off; ld.global.f32 %vb, [%off];\n"
"  fma.rn.f32 %acc, %va, %vb, %acc; add.u64 %k, %k, 1; bra L0;\n"
"ST: mad.lo.u64 %off, %m, %pN, %n; shl.b64 %off, %off, 2; add.u64 %off, %pC, %off; st.global.f32 [%off], %acc;\n"
"DONE: ret;\n"
"}\n";
)C",
R"C(
static const char l001_ptx_part1[] =
".visible .entry k_matmul_ga_f64(.param .u64 M, .param .u64 K, .param .u64 N, .param .u64 D, .param .u64 B, .param .u64 DA) {\n"
"  .reg .u32 %r<4>; .reg .u64 %m, %k, %j, %pM, %pK, %pN, %pD, %pB, %pDA, %off;\n"
"  .reg .f64 %acc, %vd, %vb, %old; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %k, %r1;\n"
"  mov.u32 %r1, %ctaid.y; mov.u32 %r2, %ntid.y; mov.u32 %r3, %tid.y; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %m, %r1;\n"
"  ld.param.u64 %pM, [M]; ld.param.u64 %pK, [K]; ld.param.u64 %pN, [N];\n"
"  setp.ge.u64 %p, %m, %pM; @%p bra DONE; setp.ge.u64 %p, %k, %pK; @%p bra DONE;\n"
"  ld.param.u64 %pD, [D]; ld.param.u64 %pB, [B]; ld.param.u64 %pDA, [DA];\n"
"  mov.f64 %acc, 0d0000000000000000; mov.u64 %j, 0;\n"
"L0: setp.ge.u64 %p, %j, %pN; @%p bra ST;\n"
"  mad.lo.u64 %off, %m, %pN, %j; shl.b64 %off, %off, 3; add.u64 %off, %pD, %off; ld.global.f64 %vd, [%off];\n"
"  mad.lo.u64 %off, %k, %pN, %j; shl.b64 %off, %off, 3; add.u64 %off, %pB, %off; ld.global.f64 %vb, [%off];\n"
"  fma.rn.f64 %acc, %vd, %vb, %acc; add.u64 %j, %j, 1; bra L0;\n"
"ST: mad.lo.u64 %off, %m, %pK, %k; shl.b64 %off, %off, 3; add.u64 %off, %pDA, %off;\n"
"  ld.global.f64 %old, [%off]; add.rn.f64 %acc, %old, %acc; st.global.f64 [%off], %acc;\n"
"DONE: ret;\n"
"}\n"
".visible .entry k_matmul_ga_f32(.param .u64 M, .param .u64 K, .param .u64 N, .param .u64 D, .param .u64 B, .param .u64 DA) {\n"
"  .reg .u32 %r<4>; .reg .u64 %m, %k, %j, %pM, %pK, %pN, %pD, %pB, %pDA, %off;\n"
"  .reg .f32 %acc, %vd, %vb, %old; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %k, %r1;\n"
"  mov.u32 %r1, %ctaid.y; mov.u32 %r2, %ntid.y; mov.u32 %r3, %tid.y; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %m, %r1;\n"
"  ld.param.u64 %pM, [M]; ld.param.u64 %pK, [K]; ld.param.u64 %pN, [N];\n"
"  setp.ge.u64 %p, %m, %pM; @%p bra DONE; setp.ge.u64 %p, %k, %pK; @%p bra DONE;\n"
"  ld.param.u64 %pD, [D]; ld.param.u64 %pB, [B]; ld.param.u64 %pDA, [DA];\n"
"  mov.f32 %acc, 0f00000000; mov.u64 %j, 0;\n"
"L0: setp.ge.u64 %p, %j, %pN; @%p bra ST;\n"
"  mad.lo.u64 %off, %m, %pN, %j; shl.b64 %off, %off, 2; add.u64 %off, %pD, %off; ld.global.f32 %vd, [%off];\n"
"  mad.lo.u64 %off, %k, %pN, %j; shl.b64 %off, %off, 2; add.u64 %off, %pB, %off; ld.global.f32 %vb, [%off];\n"
"  fma.rn.f32 %acc, %vd, %vb, %acc; add.u64 %j, %j, 1; bra L0;\n"
"ST: mad.lo.u64 %off, %m, %pK, %k; shl.b64 %off, %off, 2; add.u64 %off, %pDA, %off;\n"
"  ld.global.f32 %old, [%off]; add.rn.f32 %acc, %old, %acc; st.global.f32 [%off], %acc;\n"
"DONE: ret;\n"
"}\n"
".visible .entry k_matmul_gb_f64(.param .u64 M, .param .u64 K, .param .u64 N, .param .u64 A, .param .u64 D, .param .u64 DB) {\n"
"  .reg .u32 %r<4>; .reg .u64 %m, %k, %n, %pM, %pK, %pN, %pA, %pD, %pDB, %off;\n"
"  .reg .f64 %acc, %va, %vd, %old; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %n, %r1;\n"
"  mov.u32 %r1, %ctaid.y; mov.u32 %r2, %ntid.y; mov.u32 %r3, %tid.y; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %k, %r1;\n"
"  ld.param.u64 %pM, [M]; ld.param.u64 %pK, [K]; ld.param.u64 %pN, [N];\n"
"  setp.ge.u64 %p, %k, %pK; @%p bra DONE; setp.ge.u64 %p, %n, %pN; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pD, [D]; ld.param.u64 %pDB, [DB];\n"
"  mov.f64 %acc, 0d0000000000000000; mov.u64 %m, 0;\n"
"L0: setp.ge.u64 %p, %m, %pM; @%p bra ST;\n"
"  mad.lo.u64 %off, %m, %pK, %k; shl.b64 %off, %off, 3; add.u64 %off, %pA, %off; ld.global.f64 %va, [%off];\n"
"  mad.lo.u64 %off, %m, %pN, %n; shl.b64 %off, %off, 3; add.u64 %off, %pD, %off; ld.global.f64 %vd, [%off];\n"
"  fma.rn.f64 %acc, %va, %vd, %acc; add.u64 %m, %m, 1; bra L0;\n"
"ST: mad.lo.u64 %off, %k, %pN, %n; shl.b64 %off, %off, 3; add.u64 %off, %pDB, %off;\n"
"  ld.global.f64 %old, [%off]; add.rn.f64 %acc, %old, %acc; st.global.f64 [%off], %acc;\n"
"DONE: ret;\n"
"}\n"
".visible .entry k_matmul_gb_f32(.param .u64 M, .param .u64 K, .param .u64 N, .param .u64 A, .param .u64 D, .param .u64 DB) {\n"
"  .reg .u32 %r<4>; .reg .u64 %m, %k, %n, %pM, %pK, %pN, %pA, %pD, %pDB, %off;\n"
"  .reg .f32 %acc, %va, %vd, %old; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %n, %r1;\n"
"  mov.u32 %r1, %ctaid.y; mov.u32 %r2, %ntid.y; mov.u32 %r3, %tid.y; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %k, %r1;\n"
"  ld.param.u64 %pM, [M]; ld.param.u64 %pK, [K]; ld.param.u64 %pN, [N];\n"
"  setp.ge.u64 %p, %k, %pK; @%p bra DONE; setp.ge.u64 %p, %n, %pN; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pD, [D]; ld.param.u64 %pDB, [DB];\n"
"  mov.f32 %acc, 0f00000000; mov.u64 %m, 0;\n"
"L0: setp.ge.u64 %p, %m, %pM; @%p bra ST;\n"
"  mad.lo.u64 %off, %m, %pK, %k; shl.b64 %off, %off, 2; add.u64 %off, %pA, %off; ld.global.f32 %va, [%off];\n"
"  mad.lo.u64 %off, %m, %pN, %n; shl.b64 %off, %off, 2; add.u64 %off, %pD, %off; ld.global.f32 %vd, [%off];\n"
"  fma.rn.f32 %acc, %va, %vd, %acc; add.u64 %m, %m, 1; bra L0;\n"
"ST: mad.lo.u64 %off, %k, %pN, %n; shl.b64 %off, %off, 2; add.u64 %off, %pDB, %off;\n"
"  ld.global.f32 %old, [%off]; add.rn.f32 %acc, %old, %acc; st.global.f32 [%off], %acc;\n"
"DONE: ret;\n"
"}\n"
".visible .entry k_ewise_f64(.param .u64 A, .param .u64 B, .param .u64 O, .param .u64 N, .param .u32 mode) {\n"
"  .reg .u32 %r<5>; .reg .u64 %i, %n, %pA, %pB, %pO, %off; .reg .f64 %a, %b, %o; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pO, [O]; ld.param.u32 %r4, [mode];\n"
"  shl.b64 %off, %i, 3; add.u64 %pA, %pA, %off; add.u64 %pB, %pB, %off; add.u64 %pO, %pO, %off;\n"
"  ld.global.f64 %a, [%pA]; ld.global.f64 %b, [%pB];\n"
"  setp.eq.u32 %p, %r4, 0; @%p add.rn.f64 %o, %a, %b;\n"
"  setp.eq.u32 %p, %r4, 1; @%p sub.rn.f64 %o, %a, %b;\n"
"  setp.eq.u32 %p, %r4, 2; @%p mul.rn.f64 %o, %a, %b;\n"
"  st.global.f64 [%pO], %o; DONE: ret;\n"
"}\n"
".visible .entry k_ewise_f32(.param .u64 A, .param .u64 B, .param .u64 O, .param .u64 N, .param .u32 mode) {\n"
"  .reg .u32 %r<5>; .reg .u64 %i, %n, %pA, %pB, %pO, %off; .reg .f32 %a, %b, %o; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pO, [O]; ld.param.u32 %r4, [mode];\n"
"  shl.b64 %off, %i, 2; add.u64 %pA, %pA, %off; add.u64 %pB, %pB, %off; add.u64 %pO, %pO, %off;\n"
"  ld.global.f32 %a, [%pA]; ld.global.f32 %b, [%pB];\n"
"  setp.eq.u32 %p, %r4, 0; @%p add.rn.f32 %o, %a, %b;\n"
"  setp.eq.u32 %p, %r4, 1; @%p sub.rn.f32 %o, %a, %b;\n"
"  setp.eq.u32 %p, %r4, 2; @%p mul.rn.f32 %o, %a, %b;\n"
"  st.global.f32 [%pO], %o; DONE: ret;\n"
"}\n";
)C",
R"C(
static const char l001_ptx_part2[] =
".visible .entry k_add_bias_f64(.param .u64 A, .param .u64 B, .param .u64 O, .param .u64 R, .param .u64 C) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %tot, %pR, %pC, %c, %pA, %pB, %pO, %off; .reg .f64 %a, %b, %o; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; mul.lo.u64 %tot, %pR, %pC; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  rem.u64 %c, %i, %pC; ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pO, [O];\n"
"  shl.b64 %off, %i, 3; add.u64 %pA, %pA, %off; add.u64 %pO, %pO, %off;\n"
"  shl.b64 %off, %c, 3; add.u64 %pB, %pB, %off;\n"
"  ld.global.f64 %a, [%pA]; ld.global.f64 %b, [%pB]; add.rn.f64 %o, %a, %b; st.global.f64 [%pO], %o; DONE: ret;\n"
"}\n"
".visible .entry k_add_bias_f32(.param .u64 A, .param .u64 B, .param .u64 O, .param .u64 R, .param .u64 C) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %tot, %pR, %pC, %c, %pA, %pB, %pO, %off; .reg .f32 %a, %b, %o; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; mul.lo.u64 %tot, %pR, %pC; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  rem.u64 %c, %i, %pC; ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pO, [O];\n"
"  shl.b64 %off, %i, 2; add.u64 %pA, %pA, %off; add.u64 %pO, %pO, %off;\n"
"  shl.b64 %off, %c, 2; add.u64 %pB, %pB, %off;\n"
"  ld.global.f32 %a, [%pA]; ld.global.f32 %b, [%pB]; add.rn.f32 %o, %a, %b; st.global.f32 [%pO], %o; DONE: ret;\n"
"}\n"
".visible .entry k_unary_f64(.param .u64 A, .param .u64 O, .param .u64 N, .param .u32 mode, .param .f64 sc) {\n"
"  .reg .u32 %r<5>; .reg .u64 %i, %n, %pA, %pO, %off; .reg .f64 %x, %o, %s, %t, %u; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pO, [O]; ld.param.u32 %r4, [mode]; ld.param.f64 %s, [sc];\n"
"  shl.b64 %off, %i, 3; add.u64 %pA, %pA, %off; add.u64 %pO, %pO, %off; ld.global.f64 %x, [%pA];\n"
"  setp.eq.u32 %p, %r4, 0; @%p bra DO_SC;\n"
"  setp.eq.u32 %p, %r4, 1; @%p bra DO_TH;\n"
"  setp.eq.u32 %p, %r4, 2; @%p bra DO_RL;\n"
"  mul.rn.f64 %t, %x, %x; mul.rn.f64 %t, %t, %x;\n"
"  fma.rn.f64 %u, %t, 0d3FA6E4E26D4801F7, %x; mul.rn.f64 %u, %u, 0d3FE9884533D43651;\n"
"  call.uni (%t), l001_tanh_f64, (%u);\n"
"  add.rn.f64 %t, %t, 0d3FF0000000000000; mul.rn.f64 %o, %x, %t; mul.rn.f64 %o, %o, 0d3FE0000000000000; bra ST;\n"
"DO_SC: mul.rn.f64 %o, %x, %s; bra ST;\n"
"DO_TH: call.uni (%o), l001_tanh_f64, (%x); bra ST;\n"
"DO_RL: max.f64 %o, %x, 0d0000000000000000;\n"
"ST: st.global.f64 [%pO], %o; DONE: ret;\n"
"}\n"
".visible .entry k_unary_f32(.param .u64 A, .param .u64 O, .param .u64 N, .param .u32 mode, .param .f64 sc) {\n"
"  .reg .u32 %r<5>; .reg .u64 %i, %n, %pA, %pO, %off; .reg .f32 %xf, %of, %sf; .reg .f64 %x, %o, %t, %u; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pO, [O]; ld.param.u32 %r4, [mode]; ld.param.f64 %t, [sc];\n"
"  shl.b64 %off, %i, 2; add.u64 %pA, %pA, %off; add.u64 %pO, %pO, %off; ld.global.f32 %xf, [%pA];\n"
"  setp.eq.u32 %p, %r4, 0; @%p bra DO_SC;\n"
"  setp.eq.u32 %p, %r4, 1; @%p bra DO_TH;\n"
"  setp.eq.u32 %p, %r4, 2; @%p bra DO_RL;\n"
"  cvt.f64.f32 %x, %xf; mul.rn.f64 %t, %x, %x; mul.rn.f64 %t, %t, %x;\n"
"  fma.rn.f64 %u, %t, 0d3FA6E4E26D4801F7, %x; mul.rn.f64 %u, %u, 0d3FE9884533D43651;\n"
"  call.uni (%t), l001_tanh_f64, (%u);\n"
"  add.rn.f64 %t, %t, 0d3FF0000000000000; mul.rn.f64 %o, %x, %t; mul.rn.f64 %o, %o, 0d3FE0000000000000;\n"
"  cvt.rn.f32.f64 %of, %o; bra ST;\n"
"DO_SC: cvt.rn.f32.f64 %sf, %t; mul.rn.f32 %of, %xf, %sf; bra ST;\n"
"DO_TH: cvt.f64.f32 %x, %xf; call.uni (%o), l001_tanh_f64, (%x); cvt.rn.f32.f64 %of, %o; bra ST;\n"
"DO_RL: max.f32 %of, %xf, 0f00000000;\n"
"ST: st.global.f32 [%pO], %of; DONE: ret;\n"
"}\n"
".visible .entry k_transpose_f64(.param .u64 A, .param .u64 O, .param .u64 R, .param .u64 C) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %tot, %pR, %pC, %rr, %cc, %pA, %pO, %off; .reg .f64 %v; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; mul.lo.u64 %tot, %pR, %pC; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  div.u64 %rr, %i, %pC; rem.u64 %cc, %i, %pC; ld.param.u64 %pA, [A]; ld.param.u64 %pO, [O];\n"
"  shl.b64 %off, %i, 3; add.u64 %pA, %pA, %off; ld.global.f64 %v, [%pA];\n"
"  mad.lo.u64 %off, %cc, %pR, %rr; shl.b64 %off, %off, 3; add.u64 %pO, %pO, %off; st.global.f64 [%pO], %v; DONE: ret;\n"
"}\n"
".visible .entry k_transpose_f32(.param .u64 A, .param .u64 O, .param .u64 R, .param .u64 C) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %tot, %pR, %pC, %rr, %cc, %pA, %pO, %off; .reg .f32 %v; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; mul.lo.u64 %tot, %pR, %pC; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  div.u64 %rr, %i, %pC; rem.u64 %cc, %i, %pC; ld.param.u64 %pA, [A]; ld.param.u64 %pO, [O];\n"
"  shl.b64 %off, %i, 2; add.u64 %pA, %pA, %off; ld.global.f32 %v, [%pA];\n"
"  mad.lo.u64 %off, %cc, %pR, %rr; shl.b64 %off, %off, 2; add.u64 %pO, %pO, %off; st.global.f32 [%pO], %v; DONE: ret;\n"
"}\n"
".visible .entry k_slice_f64(.param .u64 A, .param .u64 O, .param .u64 R, .param .u64 SC, .param .u64 S, .param .u64 W) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %tot, %pR, %pSC, %pS, %pW, %rr, %cc, %pA, %pO, %off; .reg .f64 %v; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pW, [W]; mul.lo.u64 %tot, %pR, %pW; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  div.u64 %rr, %i, %pW; rem.u64 %cc, %i, %pW; ld.param.u64 %pSC, [SC]; ld.param.u64 %pS, [S];\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pO, [O];\n"
"  add.u64 %cc, %cc, %pS; mad.lo.u64 %off, %rr, %pSC, %cc; shl.b64 %off, %off, 3; add.u64 %pA, %pA, %off; ld.global.f64 %v, [%pA];\n"
"  shl.b64 %off, %i, 3; add.u64 %pO, %pO, %off; st.global.f64 [%pO], %v; DONE: ret;\n"
"}\n"
".visible .entry k_slice_f32(.param .u64 A, .param .u64 O, .param .u64 R, .param .u64 SC, .param .u64 S, .param .u64 W) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %tot, %pR, %pSC, %pS, %pW, %rr, %cc, %pA, %pO, %off; .reg .f32 %v; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pW, [W]; mul.lo.u64 %tot, %pR, %pW; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  div.u64 %rr, %i, %pW; rem.u64 %cc, %i, %pW; ld.param.u64 %pSC, [SC]; ld.param.u64 %pS, [S];\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pO, [O];\n"
"  add.u64 %cc, %cc, %pS; mad.lo.u64 %off, %rr, %pSC, %cc; shl.b64 %off, %off, 2; add.u64 %pA, %pA, %off; ld.global.f32 %v, [%pA];\n"
"  shl.b64 %off, %i, 2; add.u64 %pO, %pO, %off; st.global.f32 [%pO], %v; DONE: ret;\n"
"}\n";
)C",
R"C(
static const char l001_ptx_part3[] =
".visible .entry k_concat_f64(.param .u64 A, .param .u64 B, .param .u64 O, .param .u64 R, .param .u64 C1, .param .u64 C2) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %tot, %pR, %pC1, %pC2, %pC, %rr, %cc, %pA, %pB, %pO, %off; .reg .f64 %v; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC1, [C1]; ld.param.u64 %pC2, [C2]; add.u64 %pC, %pC1, %pC2;\n"
"  mul.lo.u64 %tot, %pR, %pC; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  div.u64 %rr, %i, %pC; rem.u64 %cc, %i, %pC; ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pO, [O];\n"
"  setp.lt.u64 %p, %cc, %pC1; @%p bra LA;\n"
"  sub.u64 %cc, %cc, %pC1; mad.lo.u64 %off, %rr, %pC2, %cc; shl.b64 %off, %off, 3; add.u64 %pB, %pB, %off; ld.global.f64 %v, [%pB]; bra ST;\n"
"LA: mad.lo.u64 %off, %rr, %pC1, %cc; shl.b64 %off, %off, 3; add.u64 %pA, %pA, %off; ld.global.f64 %v, [%pA];\n"
"ST: shl.b64 %off, %i, 3; add.u64 %pO, %pO, %off; st.global.f64 [%pO], %v; DONE: ret;\n"
"}\n"
".visible .entry k_concat_f32(.param .u64 A, .param .u64 B, .param .u64 O, .param .u64 R, .param .u64 C1, .param .u64 C2) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %tot, %pR, %pC1, %pC2, %pC, %rr, %cc, %pA, %pB, %pO, %off; .reg .f32 %v; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC1, [C1]; ld.param.u64 %pC2, [C2]; add.u64 %pC, %pC1, %pC2;\n"
"  mul.lo.u64 %tot, %pR, %pC; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  div.u64 %rr, %i, %pC; rem.u64 %cc, %i, %pC; ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pO, [O];\n"
"  setp.lt.u64 %p, %cc, %pC1; @%p bra LA;\n"
"  sub.u64 %cc, %cc, %pC1; mad.lo.u64 %off, %rr, %pC2, %cc; shl.b64 %off, %off, 2; add.u64 %pB, %pB, %off; ld.global.f32 %v, [%pB]; bra ST;\n"
"LA: mad.lo.u64 %off, %rr, %pC1, %cc; shl.b64 %off, %off, 2; add.u64 %pA, %pA, %off; ld.global.f32 %v, [%pA];\n"
"ST: shl.b64 %off, %i, 2; add.u64 %pO, %pO, %off; st.global.f32 [%pO], %v; DONE: ret;\n"
"}\n"
".visible .entry k_embed_f64(.param .u64 T, .param .u64 IDS, .param .u64 O, .param .u64 L, .param .u64 D) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %tot, %pL, %pD, %t, %d, %rid, %pT, %pIDS, %pO, %off; .reg .f64 %v; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pL, [L]; ld.param.u64 %pD, [D]; mul.lo.u64 %tot, %pL, %pD; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  div.u64 %t, %i, %pD; rem.u64 %d, %i, %pD; ld.param.u64 %pT, [T]; ld.param.u64 %pIDS, [IDS]; ld.param.u64 %pO, [O];\n"
"  shl.b64 %off, %t, 3; add.u64 %pIDS, %pIDS, %off; ld.global.u64 %rid, [%pIDS];\n"
"  mad.lo.u64 %off, %rid, %pD, %d; shl.b64 %off, %off, 3; add.u64 %pT, %pT, %off; ld.global.f64 %v, [%pT];\n"
"  shl.b64 %off, %i, 3; add.u64 %pO, %pO, %off; st.global.f64 [%pO], %v; DONE: ret;\n"
"}\n"
".visible .entry k_embed_f32(.param .u64 T, .param .u64 IDS, .param .u64 O, .param .u64 L, .param .u64 D) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %tot, %pL, %pD, %t, %d, %rid, %pT, %pIDS, %pO, %off; .reg .f32 %v; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pL, [L]; ld.param.u64 %pD, [D]; mul.lo.u64 %tot, %pL, %pD; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  div.u64 %t, %i, %pD; rem.u64 %d, %i, %pD; ld.param.u64 %pT, [T]; ld.param.u64 %pIDS, [IDS]; ld.param.u64 %pO, [O];\n"
"  shl.b64 %off, %t, 3; add.u64 %pIDS, %pIDS, %off; ld.global.u64 %rid, [%pIDS];\n"
"  mad.lo.u64 %off, %rid, %pD, %d; shl.b64 %off, %off, 2; add.u64 %pT, %pT, %off; ld.global.f32 %v, [%pT];\n"
"  shl.b64 %off, %i, 2; add.u64 %pO, %pO, %off; st.global.f32 [%pO], %v; DONE: ret;\n"
"}\n"
".visible .entry k_softmax_f64(.param .u64 A, .param .u64 O, .param .u64 R, .param .u64 C) {\n"
"  .reg .u32 %r<4>; .reg .u64 %row, %c, %pR, %pC, %base, %pA, %pO, %off; .reg .f64 %mx, %v, %sum, %e; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %row, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; setp.ge.u64 %p, %row, %pR; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pO, [O]; mul.lo.u64 %base, %row, %pC; shl.b64 %base, %base, 3;\n"
"  add.u64 %pA, %pA, %base; add.u64 %pO, %pO, %base; ld.global.f64 %mx, [%pA]; mov.u64 %c, 1;\n"
"L1: setp.ge.u64 %p, %c, %pC; @%p bra L2; shl.b64 %off, %c, 3; add.u64 %off, %pA, %off; ld.global.f64 %v, [%off];\n"
"  setp.gt.f64 %p, %v, %mx; @%p mov.f64 %mx, %v; add.u64 %c, %c, 1; bra L1;\n"
"L2: mov.f64 %sum, 0d0000000000000000; mov.u64 %c, 0;\n"
"L3: setp.ge.u64 %p, %c, %pC; @%p bra L4; shl.b64 %off, %c, 3; add.u64 %off, %pA, %off; ld.global.f64 %v, [%off];\n"
"  sub.rn.f64 %v, %v, %mx; call.uni (%e), l001_exp_f64, (%v); add.rn.f64 %sum, %sum, %e;\n"
"  shl.b64 %off, %c, 3; add.u64 %off, %pO, %off; st.global.f64 [%off], %e; add.u64 %c, %c, 1; bra L3;\n"
"L4: mov.u64 %c, 0;\n"
"L5: setp.ge.u64 %p, %c, %pC; @%p bra DONE; shl.b64 %off, %c, 3; add.u64 %off, %pO, %off;\n"
"  ld.global.f64 %v, [%off]; div.rn.f64 %v, %v, %sum; st.global.f64 [%off], %v; add.u64 %c, %c, 1; bra L5;\n"
"DONE: ret;\n"
"}\n"
".visible .entry k_softmax_f32(.param .u64 A, .param .u64 O, .param .u64 R, .param .u64 C) {\n"
"  .reg .u32 %r<4>; .reg .u64 %row, %c, %pR, %pC, %base, %pA, %pO, %off; .reg .f32 %mxf, %vf, %sumf, %ef; .reg .f64 %d, %e; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %row, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; setp.ge.u64 %p, %row, %pR; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pO, [O]; mul.lo.u64 %base, %row, %pC; shl.b64 %base, %base, 2;\n"
"  add.u64 %pA, %pA, %base; add.u64 %pO, %pO, %base; ld.global.f32 %mxf, [%pA]; mov.u64 %c, 1;\n"
"L1: setp.ge.u64 %p, %c, %pC; @%p bra L2; shl.b64 %off, %c, 2; add.u64 %off, %pA, %off; ld.global.f32 %vf, [%off];\n"
"  setp.gt.f32 %p, %vf, %mxf; @%p mov.f32 %mxf, %vf; add.u64 %c, %c, 1; bra L1;\n"
"L2: mov.f32 %sumf, 0f00000000; mov.u64 %c, 0;\n"
"L3: setp.ge.u64 %p, %c, %pC; @%p bra L4; shl.b64 %off, %c, 2; add.u64 %off, %pA, %off; ld.global.f32 %vf, [%off];\n"
"  sub.rn.f32 %vf, %vf, %mxf; cvt.f64.f32 %d, %vf; call.uni (%e), l001_exp_f64, (%d); cvt.rn.f32.f64 %ef, %e;\n"
"  add.rn.f32 %sumf, %sumf, %ef; shl.b64 %off, %c, 2; add.u64 %off, %pO, %off; st.global.f32 [%off], %ef; add.u64 %c, %c, 1; bra L3;\n"
"L4: mov.u64 %c, 0;\n"
"L5: setp.ge.u64 %p, %c, %pC; @%p bra DONE; shl.b64 %off, %c, 2; add.u64 %off, %pO, %off;\n"
"  ld.global.f32 %vf, [%off]; div.rn.f32 %vf, %vf, %sumf; st.global.f32 [%off], %vf; add.u64 %c, %c, 1; bra L5;\n"
"DONE: ret;\n"
"}\n";
)C",
R"C(
static const char l001_ptx_part4[] =
".visible .entry k_ln_f64(.param .u64 X, .param .u64 G, .param .u64 B, .param .u64 O, .param .u64 R, .param .u64 C, .param .f64 EPS) {\n"
"  .reg .u32 %r<4>; .reg .u64 %row, %c, %pR, %pC, %base, %pX, %pG, %pB, %pO, %off;\n"
"  .reg .f64 %mean, %var, %inv, %eps, %fc, %v, %d, %gv, %bv; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %row, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; setp.ge.u64 %p, %row, %pR; @%p bra DONE;\n"
"  ld.param.u64 %pX, [X]; ld.param.u64 %pG, [G]; ld.param.u64 %pB, [B]; ld.param.u64 %pO, [O]; ld.param.f64 %eps, [EPS];\n"
"  mul.lo.u64 %base, %row, %pC; shl.b64 %base, %base, 3; add.u64 %pX, %pX, %base; add.u64 %pO, %pO, %base;\n"
"  cvt.rn.f64.u64 %fc, %pC; mov.f64 %mean, 0d0000000000000000; mov.u64 %c, 0;\n"
"L1: setp.ge.u64 %p, %c, %pC; @%p bra L2; shl.b64 %off, %c, 3; add.u64 %off, %pX, %off; ld.global.f64 %v, [%off];\n"
"  add.rn.f64 %mean, %mean, %v; add.u64 %c, %c, 1; bra L1;\n"
"L2: div.rn.f64 %mean, %mean, %fc; mov.f64 %var, 0d0000000000000000; mov.u64 %c, 0;\n"
"L3: setp.ge.u64 %p, %c, %pC; @%p bra L4; shl.b64 %off, %c, 3; add.u64 %off, %pX, %off; ld.global.f64 %v, [%off];\n"
"  sub.rn.f64 %d, %v, %mean; fma.rn.f64 %var, %d, %d, %var; add.u64 %c, %c, 1; bra L3;\n"
"L4: div.rn.f64 %var, %var, %fc; add.rn.f64 %var, %var, %eps; sqrt.rn.f64 %inv, %var; div.rn.f64 %inv, 0d3FF0000000000000, %inv;\n"
"  mov.u64 %c, 0;\n"
"L5: setp.ge.u64 %p, %c, %pC; @%p bra DONE; shl.b64 %off, %c, 3;\n"
"  add.u64 %base, %pX, %off; ld.global.f64 %v, [%base]; add.u64 %base, %pG, %off; ld.global.f64 %gv, [%base];\n"
"  add.u64 %base, %pB, %off; ld.global.f64 %bv, [%base];\n"
"  sub.rn.f64 %d, %v, %mean; mul.rn.f64 %d, %d, %inv; fma.rn.f64 %v, %d, %gv, %bv;\n"
"  add.u64 %base, %pO, %off; st.global.f64 [%base], %v; add.u64 %c, %c, 1; bra L5;\n"
"DONE: ret;\n"
"}\n"
".visible .entry k_ln_f32(.param .u64 X, .param .u64 G, .param .u64 B, .param .u64 O, .param .u64 R, .param .u64 C, .param .f64 EPS) {\n"
"  .reg .u32 %r<4>; .reg .u64 %row, %c, %pR, %pC, %base, %pX, %pG, %pB, %pO, %off;\n"
"  .reg .f32 %vf, %gf, %bf; .reg .f64 %mean, %var, %inv, %eps, %fc, %v, %d, %gv, %bv; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %row, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; setp.ge.u64 %p, %row, %pR; @%p bra DONE;\n"
"  ld.param.u64 %pX, [X]; ld.param.u64 %pG, [G]; ld.param.u64 %pB, [B]; ld.param.u64 %pO, [O]; ld.param.f64 %eps, [EPS];\n"
"  mul.lo.u64 %base, %row, %pC; shl.b64 %base, %base, 2; add.u64 %pX, %pX, %base; add.u64 %pO, %pO, %base;\n"
"  cvt.rn.f64.u64 %fc, %pC; mov.f64 %mean, 0d0000000000000000; mov.u64 %c, 0;\n"
"L1: setp.ge.u64 %p, %c, %pC; @%p bra L2; shl.b64 %off, %c, 2; add.u64 %off, %pX, %off; ld.global.f32 %vf, [%off];\n"
"  cvt.f64.f32 %v, %vf; add.rn.f64 %mean, %mean, %v; add.u64 %c, %c, 1; bra L1;\n"
"L2: div.rn.f64 %mean, %mean, %fc; mov.f64 %var, 0d0000000000000000; mov.u64 %c, 0;\n"
"L3: setp.ge.u64 %p, %c, %pC; @%p bra L4; shl.b64 %off, %c, 2; add.u64 %off, %pX, %off; ld.global.f32 %vf, [%off];\n"
"  cvt.f64.f32 %v, %vf; sub.rn.f64 %d, %v, %mean; fma.rn.f64 %var, %d, %d, %var; add.u64 %c, %c, 1; bra L3;\n"
"L4: div.rn.f64 %var, %var, %fc; add.rn.f64 %var, %var, %eps; sqrt.rn.f64 %inv, %var; div.rn.f64 %inv, 0d3FF0000000000000, %inv;\n"
"  mov.u64 %c, 0;\n"
"L5: setp.ge.u64 %p, %c, %pC; @%p bra DONE; shl.b64 %off, %c, 2;\n"
"  add.u64 %base, %pX, %off; ld.global.f32 %vf, [%base]; add.u64 %base, %pG, %off; ld.global.f32 %gf, [%base];\n"
"  add.u64 %base, %pB, %off; ld.global.f32 %bf, [%base];\n"
"  cvt.f64.f32 %v, %vf; cvt.f64.f32 %gv, %gf; cvt.f64.f32 %bv, %bf;\n"
"  sub.rn.f64 %d, %v, %mean; mul.rn.f64 %d, %d, %inv; fma.rn.f64 %v, %d, %gv, %bv;\n"
"  cvt.rn.f32.f64 %vf, %v; add.u64 %base, %pO, %off; st.global.f32 [%base], %vf; add.u64 %c, %c, 1; bra L5;\n"
"DONE: ret;\n"
"}\n"
".visible .entry k_reduce_f64(.param .u64 A, .param .u64 B, .param .u64 O, .param .u64 N, .param .u32 mode) {\n"
"  .reg .u32 %m; .reg .u64 %i, %n, %pA, %pB, %pO, %off; .reg .f64 %acc, %va, %vb, %d, %fn; .reg .pred %p;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pO, [O]; ld.param.u64 %n, [N]; ld.param.u32 %m, [mode];\n"
"  mov.f64 %acc, 0d0000000000000000; mov.u64 %i, 0;\n"
"L0: setp.ge.u64 %p, %i, %n; @%p bra FIN; shl.b64 %off, %i, 3; add.u64 %off, %pA, %off; ld.global.f64 %va, [%off];\n"
"  setp.eq.u32 %p, %m, 2; @%p bra MSE; add.rn.f64 %acc, %acc, %va; bra NX;\n"
"MSE: shl.b64 %off, %i, 3; add.u64 %off, %pB, %off; ld.global.f64 %vb, [%off]; sub.rn.f64 %d, %va, %vb; fma.rn.f64 %acc, %d, %d, %acc;\n"
"NX: add.u64 %i, %i, 1; bra L0;\n"
"FIN: setp.ne.u32 %p, %m, 0; @%p cvt.rn.f64.u64 %fn, %n; @%p div.rn.f64 %acc, %acc, %fn;\n"
"  st.global.f64 [%pO], %acc; ret;\n"
"}\n"
".visible .entry k_reduce_f32(.param .u64 A, .param .u64 B, .param .u64 O, .param .u64 N, .param .u32 mode) {\n"
"  .reg .u32 %m; .reg .u64 %i, %n, %pA, %pB, %pO, %off; .reg .f32 %acc, %va, %vb, %d, %fn; .reg .pred %p;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pO, [O]; ld.param.u64 %n, [N]; ld.param.u32 %m, [mode];\n"
"  mov.f32 %acc, 0f00000000; mov.u64 %i, 0;\n"
"L0: setp.ge.u64 %p, %i, %n; @%p bra FIN; shl.b64 %off, %i, 2; add.u64 %off, %pA, %off; ld.global.f32 %va, [%off];\n"
"  setp.eq.u32 %p, %m, 2; @%p bra MSE; add.rn.f32 %acc, %acc, %va; bra NX;\n"
"MSE: shl.b64 %off, %i, 2; add.u64 %off, %pB, %off; ld.global.f32 %vb, [%off]; sub.rn.f32 %d, %va, %vb; fma.rn.f32 %acc, %d, %d, %acc;\n"
"NX: add.u64 %i, %i, 1; bra L0;\n"
"FIN: setp.ne.u32 %p, %m, 0; @%p cvt.rn.f32.u64 %fn, %n; @%p div.rn.f32 %acc, %acc, %fn;\n"
"  st.global.f32 [%pO], %acc; ret;\n"
"}\n"
".visible .entry k_ce_f64(.param .u64 A, .param .u64 B, .param .u64 O, .param .u64 R, .param .u64 C) {\n"
"  .reg .u64 %r, %c, %pR, %pC, %pA, %pB, %pO, %base, %off;\n"
"  .reg .f64 %tot, %mx, %sum, %ls, %v, %t, %e, %fr; .reg .pred %p;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pO, [O]; ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C];\n"
"  mov.f64 %tot, 0d0000000000000000; mov.u64 %r, 0;\n"
"LR: setp.ge.u64 %p, %r, %pR; @%p bra FIN; mul.lo.u64 %base, %r, %pC; shl.b64 %base, %base, 3;\n"
"  add.u64 %off, %pA, %base; ld.global.f64 %mx, [%off]; mov.u64 %c, 1;\n"
"L1: setp.ge.u64 %p, %c, %pC; @%p bra L2; shl.b64 %off, %c, 3; add.u64 %off, %off, %base; add.u64 %off, %pA, %off;\n"
"  ld.global.f64 %v, [%off]; setp.gt.f64 %p, %v, %mx; @%p mov.f64 %mx, %v; add.u64 %c, %c, 1; bra L1;\n"
"L2: mov.f64 %sum, 0d0000000000000000; mov.u64 %c, 0;\n"
"L3: setp.ge.u64 %p, %c, %pC; @%p bra L4; shl.b64 %off, %c, 3; add.u64 %off, %off, %base; add.u64 %off, %pA, %off;\n"
"  ld.global.f64 %v, [%off]; sub.rn.f64 %v, %v, %mx; call.uni (%e), l001_exp_f64, (%v); add.rn.f64 %sum, %sum, %e; add.u64 %c, %c, 1; bra L3;\n"
"L4: call.uni (%ls), l001_log_f64, (%sum); mov.u64 %c, 0;\n"
"L5: setp.ge.u64 %p, %c, %pC; @%p bra NR; shl.b64 %off, %c, 3; add.u64 %off, %off, %base;\n"
"  add.u64 %off, %pB, %off; ld.global.f64 %t, [%off]; setp.eq.f64 %p, %t, 0d0000000000000000; @%p bra NC;\n"
"  shl.b64 %off, %c, 3; add.u64 %off, %off, %base; add.u64 %off, %pA, %off; ld.global.f64 %v, [%off];\n"
"  sub.rn.f64 %v, %v, %mx; sub.rn.f64 %v, %v, %ls; mul.rn.f64 %v, %t, %v; sub.rn.f64 %tot, %tot, %v;\n"
"NC: add.u64 %c, %c, 1; bra L5;\n"
"NR: add.u64 %r, %r, 1; bra LR;\n"
"FIN: cvt.rn.f64.u64 %fr, %pR; div.rn.f64 %tot, %tot, %fr; st.global.f64 [%pO], %tot; ret;\n"
"}\n"
".visible .entry k_ce_f32(.param .u64 A, .param .u64 B, .param .u64 O, .param .u64 R, .param .u64 C) {\n"
"  .reg .u64 %r, %c, %pR, %pC, %pA, %pB, %pO, %base, %off;\n"
"  .reg .f32 %tot, %mx, %sum, %ls, %v, %t, %ef, %fr; .reg .f64 %d, %e; .reg .pred %p;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pO, [O]; ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C];\n"
"  mov.f32 %tot, 0f00000000; mov.u64 %r, 0;\n"
"LR: setp.ge.u64 %p, %r, %pR; @%p bra FIN; mul.lo.u64 %base, %r, %pC; shl.b64 %base, %base, 2;\n"
"  add.u64 %off, %pA, %base; ld.global.f32 %mx, [%off]; mov.u64 %c, 1;\n"
"L1: setp.ge.u64 %p, %c, %pC; @%p bra L2; shl.b64 %off, %c, 2; add.u64 %off, %off, %base; add.u64 %off, %pA, %off;\n"
"  ld.global.f32 %v, [%off]; setp.gt.f32 %p, %v, %mx; @%p mov.f32 %mx, %v; add.u64 %c, %c, 1; bra L1;\n"
"L2: mov.f32 %sum, 0f00000000; mov.u64 %c, 0;\n"
"L3: setp.ge.u64 %p, %c, %pC; @%p bra L4; shl.b64 %off, %c, 2; add.u64 %off, %off, %base; add.u64 %off, %pA, %off;\n"
"  ld.global.f32 %v, [%off]; sub.rn.f32 %v, %v, %mx; cvt.f64.f32 %d, %v; call.uni (%e), l001_exp_f64, (%d); cvt.rn.f32.f64 %ef, %e;\n"
"  add.rn.f32 %sum, %sum, %ef; add.u64 %c, %c, 1; bra L3;\n"
"L4: cvt.f64.f32 %d, %sum; call.uni (%e), l001_log_f64, (%d); cvt.rn.f32.f64 %ls, %e; mov.u64 %c, 0;\n"
"L5: setp.ge.u64 %p, %c, %pC; @%p bra NR; shl.b64 %off, %c, 2; add.u64 %off, %off, %base;\n"
"  add.u64 %off, %pB, %off; ld.global.f32 %t, [%off]; setp.eq.f32 %p, %t, 0f00000000; @%p bra NC;\n"
"  shl.b64 %off, %c, 2; add.u64 %off, %off, %base; add.u64 %off, %pA, %off; ld.global.f32 %v, [%off];\n"
"  sub.rn.f32 %v, %v, %mx; sub.rn.f32 %v, %v, %ls; mul.rn.f32 %v, %t, %v; sub.rn.f32 %tot, %tot, %v;\n"
"NC: add.u64 %c, %c, 1; bra L5;\n"
"NR: add.u64 %r, %r, 1; bra LR;\n"
"FIN: cvt.rn.f32.u64 %fr, %pR; div.rn.f32 %tot, %tot, %fr; st.global.f32 [%pO], %tot; ret;\n"
"}\n";
)C",
R"C(
static const char l001_ptx_part5[] =
".visible .entry k_axpy_f64(.param .u64 DST, .param .u64 SRC, .param .u64 N, .param .f64 AL) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %n, %pD, %pS, %off; .reg .f64 %d, %s, %a; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pD, [DST]; ld.param.u64 %pS, [SRC]; ld.param.f64 %a, [AL];\n"
"  shl.b64 %off, %i, 3; add.u64 %pD, %pD, %off; add.u64 %pS, %pS, %off;\n"
"  ld.global.f64 %d, [%pD]; ld.global.f64 %s, [%pS]; fma.rn.f64 %d, %a, %s, %d; st.global.f64 [%pD], %d; DONE: ret;\n"
"}\n"
".visible .entry k_axpy_f32(.param .u64 DST, .param .u64 SRC, .param .u64 N, .param .f64 AL) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %n, %pD, %pS, %off; .reg .f32 %d, %s, %a; .reg .f64 %ad; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pD, [DST]; ld.param.u64 %pS, [SRC]; ld.param.f64 %ad, [AL]; cvt.rn.f32.f64 %a, %ad;\n"
"  shl.b64 %off, %i, 2; add.u64 %pD, %pD, %off; add.u64 %pS, %pS, %off;\n"
"  ld.global.f32 %d, [%pD]; ld.global.f32 %s, [%pS]; fma.rn.f32 %d, %a, %s, %d; st.global.f32 [%pD], %d; DONE: ret;\n"
"}\n"
".visible .entry k_mul_bwd_f64(.param .u64 DO, .param .u64 OT, .param .u64 DST, .param .u64 N) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %n, %p1, %p2, %p3, %off; .reg .f64 %a, %b, %d; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %p1, [DO]; ld.param.u64 %p2, [OT]; ld.param.u64 %p3, [DST];\n"
"  shl.b64 %off, %i, 3; add.u64 %p1, %p1, %off; add.u64 %p2, %p2, %off; add.u64 %p3, %p3, %off;\n"
"  ld.global.f64 %a, [%p1]; ld.global.f64 %b, [%p2]; ld.global.f64 %d, [%p3]; fma.rn.f64 %d, %a, %b, %d; st.global.f64 [%p3], %d; DONE: ret;\n"
"}\n"
".visible .entry k_mul_bwd_f32(.param .u64 DO, .param .u64 OT, .param .u64 DST, .param .u64 N) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %n, %p1, %p2, %p3, %off; .reg .f32 %a, %b, %d; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %p1, [DO]; ld.param.u64 %p2, [OT]; ld.param.u64 %p3, [DST];\n"
"  shl.b64 %off, %i, 2; add.u64 %p1, %p1, %off; add.u64 %p2, %p2, %off; add.u64 %p3, %p3, %off;\n"
"  ld.global.f32 %a, [%p1]; ld.global.f32 %b, [%p2]; ld.global.f32 %d, [%p3]; fma.rn.f32 %d, %a, %b, %d; st.global.f32 [%p3], %d; DONE: ret;\n"
"}\n"
".visible .entry k_add_bias_bwd_f64(.param .u64 DO, .param .u64 DB, .param .u64 R, .param .u64 C) {\n"
"  .reg .u32 %r<4>; .reg .u64 %c, %rr, %pR, %pC, %pD, %pB, %off; .reg .f64 %acc, %v; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %c, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; setp.ge.u64 %p, %c, %pC; @%p bra DONE;\n"
"  ld.param.u64 %pD, [DO]; ld.param.u64 %pB, [DB]; shl.b64 %off, %c, 3; add.u64 %pB, %pB, %off; ld.global.f64 %acc, [%pB]; mov.u64 %rr, 0;\n"
"L0: setp.ge.u64 %p, %rr, %pR; @%p bra ST; mad.lo.u64 %off, %rr, %pC, %c; shl.b64 %off, %off, 3; add.u64 %off, %pD, %off;\n"
"  ld.global.f64 %v, [%off]; add.rn.f64 %acc, %acc, %v; add.u64 %rr, %rr, 1; bra L0;\n"
"ST: st.global.f64 [%pB], %acc; DONE: ret;\n"
"}\n"
".visible .entry k_add_bias_bwd_f32(.param .u64 DO, .param .u64 DB, .param .u64 R, .param .u64 C) {\n"
"  .reg .u32 %r<4>; .reg .u64 %c, %rr, %pR, %pC, %pD, %pB, %off; .reg .f32 %acc, %v; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %c, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; setp.ge.u64 %p, %c, %pC; @%p bra DONE;\n"
"  ld.param.u64 %pD, [DO]; ld.param.u64 %pB, [DB]; shl.b64 %off, %c, 2; add.u64 %pB, %pB, %off; ld.global.f32 %acc, [%pB]; mov.u64 %rr, 0;\n"
"L0: setp.ge.u64 %p, %rr, %pR; @%p bra ST; mad.lo.u64 %off, %rr, %pC, %c; shl.b64 %off, %off, 2; add.u64 %off, %pD, %off;\n"
"  ld.global.f32 %v, [%off]; add.rn.f32 %acc, %acc, %v; add.u64 %rr, %rr, 1; bra L0;\n"
"ST: st.global.f32 [%pB], %acc; DONE: ret;\n"
"}\n"
".visible .entry k_unary_bwd_f64(.param .u64 A, .param .u64 Y, .param .u64 DO, .param .u64 DA, .param .u64 N, .param .u32 mode) {\n"
"  .reg .u32 %r<5>; .reg .u64 %i, %n, %pA, %pY, %pDO, %pDA, %off; .reg .f64 %x, %y, %do, %da, %t, %u, %du, %dy; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pY, [Y]; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDA, [DA]; ld.param.u32 %r4, [mode];\n"
"  shl.b64 %off, %i, 3; add.u64 %pA, %pA, %off; add.u64 %pY, %pY, %off; add.u64 %pDO, %pDO, %off; add.u64 %pDA, %pDA, %off;\n"
"  ld.global.f64 %do, [%pDO]; ld.global.f64 %da, [%pDA];\n"
"  setp.eq.u32 %p, %r4, 1; @%p bra TH; setp.eq.u32 %p, %r4, 2; @%p bra RL;\n"
"  ld.global.f64 %x, [%pA]; mul.rn.f64 %t, %x, %x; mul.rn.f64 %u, %t, %x;\n"
"  fma.rn.f64 %u, %u, 0d3FA6E4E26D4801F7, %x; mul.rn.f64 %u, %u, 0d3FE9884533D43651; call.uni (%y), l001_tanh_f64, (%u);\n"
"  fma.rn.f64 %du, %t, 0d3FC12BA9D1F60179, 0d3FF0000000000000; mul.rn.f64 %du, %du, 0d3FE9884533D43651;\n"
"  mul.rn.f64 %t, %y, %y; sub.rn.f64 %t, 0d3FF0000000000000, %t; mul.rn.f64 %t, %t, %du; mul.rn.f64 %t, %t, %x;\n"
"  add.rn.f64 %dy, 0d3FF0000000000000, %y; add.rn.f64 %dy, %dy, %t; mul.rn.f64 %dy, %dy, 0d3FE0000000000000;\n"
"  fma.rn.f64 %da, %do, %dy, %da; bra ST;\n"
"TH: ld.global.f64 %y, [%pY]; mul.rn.f64 %t, %y, %y; sub.rn.f64 %t, 0d3FF0000000000000, %t; fma.rn.f64 %da, %do, %t, %da; bra ST;\n"
"RL: ld.global.f64 %x, [%pA]; setp.gt.f64 %p, %x, 0d0000000000000000; @%p add.rn.f64 %da, %da, %do;\n"
"ST: st.global.f64 [%pDA], %da; DONE: ret;\n"
"}\n"
".visible .entry k_unary_bwd_f32(.param .u64 A, .param .u64 Y, .param .u64 DO, .param .u64 DA, .param .u64 N, .param .u32 mode) {\n"
"  .reg .u32 %r<5>; .reg .u64 %i, %n, %pA, %pY, %pDO, %pDA, %off; .reg .f32 %xf, %yf, %dof, %daf, %tf; .reg .f64 %x, %y, %t, %u, %du, %dy; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pY, [Y]; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDA, [DA]; ld.param.u32 %r4, [mode];\n"
"  shl.b64 %off, %i, 2; add.u64 %pA, %pA, %off; add.u64 %pY, %pY, %off; add.u64 %pDO, %pDO, %off; add.u64 %pDA, %pDA, %off;\n"
"  ld.global.f32 %dof, [%pDO]; ld.global.f32 %daf, [%pDA];\n"
"  setp.eq.u32 %p, %r4, 1; @%p bra TH; setp.eq.u32 %p, %r4, 2; @%p bra RL;\n"
"  ld.global.f32 %xf, [%pA]; cvt.f64.f32 %x, %xf; mul.rn.f64 %t, %x, %x; mul.rn.f64 %u, %t, %x;\n"
"  fma.rn.f64 %u, %u, 0d3FA6E4E26D4801F7, %x; mul.rn.f64 %u, %u, 0d3FE9884533D43651; call.uni (%y), l001_tanh_f64, (%u);\n"
"  fma.rn.f64 %du, %t, 0d3FC12BA9D1F60179, 0d3FF0000000000000; mul.rn.f64 %du, %du, 0d3FE9884533D43651;\n"
"  mul.rn.f64 %t, %y, %y; sub.rn.f64 %t, 0d3FF0000000000000, %t; mul.rn.f64 %t, %t, %du; mul.rn.f64 %t, %t, %x;\n"
"  add.rn.f64 %dy, 0d3FF0000000000000, %y; add.rn.f64 %dy, %dy, %t; mul.rn.f64 %dy, %dy, 0d3FE0000000000000;\n"
"  cvt.rn.f32.f64 %tf, %dy; fma.rn.f32 %daf, %dof, %tf, %daf; bra ST;\n"
"TH: ld.global.f32 %yf, [%pY]; mul.rn.f32 %tf, %yf, %yf; sub.rn.f32 %tf, 0f3F800000, %tf; fma.rn.f32 %daf, %dof, %tf, %daf; bra ST;\n"
"RL: ld.global.f32 %xf, [%pA]; setp.gt.f32 %p, %xf, 0f00000000; @%p add.rn.f32 %daf, %daf, %dof;\n"
"ST: st.global.f32 [%pDA], %daf; DONE: ret;\n"
"}\n";
)C",
R"C(
static const char l001_ptx_part6[] =
".visible .entry k_bcast_add_f64(.param .u64 DST, .param .u64 SP, .param .u64 N, .param .f64 SC) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %n, %pD, %pS, %off; .reg .f64 %d, %s, %sc; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pD, [DST]; ld.param.u64 %pS, [SP]; ld.param.f64 %sc, [SC];\n"
"  ld.global.f64 %s, [%pS]; shl.b64 %off, %i, 3; add.u64 %pD, %pD, %off; ld.global.f64 %d, [%pD];\n"
"  fma.rn.f64 %d, %s, %sc, %d; st.global.f64 [%pD], %d; DONE: ret;\n"
"}\n"
".visible .entry k_bcast_add_f32(.param .u64 DST, .param .u64 SP, .param .u64 N, .param .f64 SC) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %n, %pD, %pS, %off; .reg .f32 %d, %s, %sc; .reg .f64 %scd; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pD, [DST]; ld.param.u64 %pS, [SP]; ld.param.f64 %scd, [SC]; cvt.rn.f32.f64 %sc, %scd;\n"
"  ld.global.f32 %s, [%pS]; shl.b64 %off, %i, 2; add.u64 %pD, %pD, %off; ld.global.f32 %d, [%pD];\n"
"  fma.rn.f32 %d, %s, %sc, %d; st.global.f32 [%pD], %d; DONE: ret;\n"
"}\n"
".visible .entry k_mse_bwd_f64(.param .u64 A, .param .u64 B, .param .u64 DO, .param .u64 DA, .param .u64 DB, .param .u64 N, .param .u32 fA, .param .u32 fB) {\n"
"  .reg .u32 %r<6>; .reg .u64 %i, %n, %pA, %pB, %pDO, %pDA, %pDB, %off; .reg .f64 %va, %vb, %sc, %diff, %g, %fn; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDA, [DA]; ld.param.u64 %pDB, [DB];\n"
"  ld.param.u32 %r4, [fA]; ld.param.u32 %r5, [fB];\n"
"  ld.global.f64 %sc, [%pDO]; cvt.rn.f64.u64 %fn, %n; div.rn.f64 %fn, 0d4000000000000000, %fn; mul.rn.f64 %sc, %sc, %fn;\n"
"  shl.b64 %off, %i, 3; add.u64 %pA, %pA, %off; add.u64 %pB, %pB, %off; ld.global.f64 %va, [%pA]; ld.global.f64 %vb, [%pB];\n"
"  sub.rn.f64 %diff, %va, %vb; mul.rn.f64 %diff, %sc, %diff;\n"
"  setp.ne.u32 %p, %r4, 0; @%p add.u64 %pDA, %pDA, %off; @%p ld.global.f64 %g, [%pDA]; @%p add.rn.f64 %g, %g, %diff; @%p st.global.f64 [%pDA], %g;\n"
"  setp.ne.u32 %p, %r5, 0; @%p add.u64 %pDB, %pDB, %off; @%p ld.global.f64 %g, [%pDB]; @%p sub.rn.f64 %g, %g, %diff; @%p st.global.f64 [%pDB], %g;\n"
"DONE: ret;\n"
"}\n"
".visible .entry k_mse_bwd_f32(.param .u64 A, .param .u64 B, .param .u64 DO, .param .u64 DA, .param .u64 DB, .param .u64 N, .param .u32 fA, .param .u32 fB) {\n"
"  .reg .u32 %r<6>; .reg .u64 %i, %n, %pA, %pB, %pDO, %pDA, %pDB, %off; .reg .f32 %va, %vb, %sc, %diff, %g, %fn; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDA, [DA]; ld.param.u64 %pDB, [DB];\n"
"  ld.param.u32 %r4, [fA]; ld.param.u32 %r5, [fB];\n"
"  ld.global.f32 %sc, [%pDO]; cvt.rn.f32.u64 %fn, %n; div.rn.f32 %fn, 0f40000000, %fn; mul.rn.f32 %sc, %sc, %fn;\n"
"  shl.b64 %off, %i, 2; add.u64 %pA, %pA, %off; add.u64 %pB, %pB, %off; ld.global.f32 %va, [%pA]; ld.global.f32 %vb, [%pB];\n"
"  sub.rn.f32 %diff, %va, %vb; mul.rn.f32 %diff, %sc, %diff;\n"
"  setp.ne.u32 %p, %r4, 0; @%p add.u64 %pDA, %pDA, %off; @%p ld.global.f32 %g, [%pDA]; @%p add.rn.f32 %g, %g, %diff; @%p st.global.f32 [%pDA], %g;\n"
"  setp.ne.u32 %p, %r5, 0; @%p add.u64 %pDB, %pDB, %off; @%p ld.global.f32 %g, [%pDB]; @%p sub.rn.f32 %g, %g, %diff; @%p st.global.f32 [%pDB], %g;\n"
"DONE: ret;\n"
"}\n"
".visible .entry k_ce_bwd_f64(.param .u64 A, .param .u64 B, .param .u64 DO, .param .u64 DA, .param .u64 DB, .param .u64 R, .param .u64 C, .param .u32 fA, .param .u32 fB) {\n"
"  .reg .u32 %r<6>; .reg .u64 %row, %c, %pR, %pC, %base, %pA, %pB, %pDO, %pDA, %pDB, %off;\n"
"  .reg .f64 %invb, %mx, %se, %ts, %ls, %v, %t, %lp, %pr, %g, %fr; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %row, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; setp.ge.u64 %p, %row, %pR; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDA, [DA]; ld.param.u64 %pDB, [DB];\n"
"  ld.param.u32 %r4, [fA]; ld.param.u32 %r5, [fB];\n"
"  ld.global.f64 %invb, [%pDO]; cvt.rn.f64.u64 %fr, %pR; div.rn.f64 %invb, %invb, %fr;\n"
"  mul.lo.u64 %base, %row, %pC; shl.b64 %base, %base, 3; add.u64 %pA, %pA, %base; add.u64 %pB, %pB, %base;\n"
"  ld.global.f64 %mx, [%pA]; mov.u64 %c, 1;\n"
"L1: setp.ge.u64 %p, %c, %pC; @%p bra L2; shl.b64 %off, %c, 3; add.u64 %off, %pA, %off; ld.global.f64 %v, [%off];\n"
"  setp.gt.f64 %p, %v, %mx; @%p mov.f64 %mx, %v; add.u64 %c, %c, 1; bra L1;\n"
"L2: mov.f64 %se, 0d0000000000000000; mov.f64 %ts, 0d0000000000000000; mov.u64 %c, 0;\n"
"L3: setp.ge.u64 %p, %c, %pC; @%p bra L4; shl.b64 %off, %c, 3; add.u64 %off, %pA, %off; ld.global.f64 %v, [%off];\n"
"  sub.rn.f64 %v, %v, %mx; call.uni (%pr), l001_exp_f64, (%v); add.rn.f64 %se, %se, %pr;\n"
"  shl.b64 %off, %c, 3; add.u64 %off, %pB, %off; ld.global.f64 %t, [%off]; add.rn.f64 %ts, %ts, %t; add.u64 %c, %c, 1; bra L3;\n"
"L4: call.uni (%ls), l001_log_f64, (%se); mov.u64 %c, 0;\n"
"L5: setp.ge.u64 %p, %c, %pC; @%p bra DONE; shl.b64 %off, %c, 3;\n"
"  add.u64 %off, %pA, %off; ld.global.f64 %v, [%off]; shl.b64 %off, %c, 3; add.u64 %off, %pB, %off; ld.global.f64 %t, [%off];\n"
"  sub.rn.f64 %lp, %v, %mx; sub.rn.f64 %lp, %lp, %ls; call.uni (%pr), l001_exp_f64, (%lp);\n"
"  setp.ne.u32 %p, %r4, 0; @%p bra DO_A; bra CK_B;\n"
"DO_A: shl.b64 %off, %c, 3; add.u64 %off, %off, %base; add.u64 %off, %pDA, %off;\n"
"  ld.global.f64 %g, [%off]; fma.rn.f64 %v, %pr, %ts, 0d0000000000000000; sub.rn.f64 %v, %v, %t; fma.rn.f64 %g, %invb, %v, %g; st.global.f64 [%off], %g;\n"
"CK_B: setp.ne.u32 %p, %r5, 0; @%p bra DO_B; bra NC;\n"
"DO_B: shl.b64 %off, %c, 3; add.u64 %off, %off, %base; add.u64 %off, %pDB, %off;\n"
"  ld.global.f64 %g, [%off]; neg.f64 %v, %invb; fma.rn.f64 %g, %v, %lp, %g; st.global.f64 [%off], %g;\n"
"NC: add.u64 %c, %c, 1; bra L5; DONE: ret;\n"
"}\n"
".visible .entry k_ce_bwd_f32(.param .u64 A, .param .u64 B, .param .u64 DO, .param .u64 DA, .param .u64 DB, .param .u64 R, .param .u64 C, .param .u32 fA, .param .u32 fB) {\n"
"  .reg .u32 %r<6>; .reg .u64 %row, %c, %pR, %pC, %base, %pA, %pB, %pDO, %pDA, %pDB, %off;\n"
"  .reg .f32 %invb, %mx, %se, %ts, %ls, %v, %t, %lp, %pr, %g, %fr; .reg .f64 %d, %e; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %row, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; setp.ge.u64 %p, %row, %pR; @%p bra DONE;\n"
"  ld.param.u64 %pA, [A]; ld.param.u64 %pB, [B]; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDA, [DA]; ld.param.u64 %pDB, [DB];\n"
"  ld.param.u32 %r4, [fA]; ld.param.u32 %r5, [fB];\n"
"  ld.global.f32 %invb, [%pDO]; cvt.rn.f32.u64 %fr, %pR; div.rn.f32 %invb, %invb, %fr;\n"
"  mul.lo.u64 %base, %row, %pC; shl.b64 %base, %base, 2; add.u64 %pA, %pA, %base; add.u64 %pB, %pB, %base;\n"
"  ld.global.f32 %mx, [%pA]; mov.u64 %c, 1;\n"
"L1: setp.ge.u64 %p, %c, %pC; @%p bra L2; shl.b64 %off, %c, 2; add.u64 %off, %pA, %off; ld.global.f32 %v, [%off];\n"
"  setp.gt.f32 %p, %v, %mx; @%p mov.f32 %mx, %v; add.u64 %c, %c, 1; bra L1;\n"
"L2: mov.f32 %se, 0f00000000; mov.f32 %ts, 0f00000000; mov.u64 %c, 0;\n"
"L3: setp.ge.u64 %p, %c, %pC; @%p bra L4; shl.b64 %off, %c, 2; add.u64 %off, %pA, %off; ld.global.f32 %v, [%off];\n"
"  sub.rn.f32 %v, %v, %mx; cvt.f64.f32 %d, %v; call.uni (%e), l001_exp_f64, (%d); cvt.rn.f32.f64 %pr, %e; add.rn.f32 %se, %se, %pr;\n"
"  shl.b64 %off, %c, 2; add.u64 %off, %pB, %off; ld.global.f32 %t, [%off]; add.rn.f32 %ts, %ts, %t; add.u64 %c, %c, 1; bra L3;\n"
"L4: cvt.f64.f32 %d, %se; call.uni (%e), l001_log_f64, (%d); cvt.rn.f32.f64 %ls, %e; mov.u64 %c, 0;\n"
"L5: setp.ge.u64 %p, %c, %pC; @%p bra DONE; shl.b64 %off, %c, 2;\n"
"  add.u64 %off, %pA, %off; ld.global.f32 %v, [%off]; shl.b64 %off, %c, 2; add.u64 %off, %pB, %off; ld.global.f32 %t, [%off];\n"
"  sub.rn.f32 %lp, %v, %mx; sub.rn.f32 %lp, %lp, %ls; cvt.f64.f32 %d, %lp; call.uni (%e), l001_exp_f64, (%d); cvt.rn.f32.f64 %pr, %e;\n"
"  setp.ne.u32 %p, %r4, 0; @%p bra DO_A; bra CK_B;\n"
"DO_A: shl.b64 %off, %c, 2; add.u64 %off, %off, %base; add.u64 %off, %pDA, %off;\n"
"  ld.global.f32 %g, [%off]; mul.rn.f32 %v, %pr, %ts; sub.rn.f32 %v, %v, %t; fma.rn.f32 %g, %invb, %v, %g; st.global.f32 [%off], %g;\n"
"CK_B: setp.ne.u32 %p, %r5, 0; @%p bra DO_B; bra NC;\n"
"DO_B: shl.b64 %off, %c, 2; add.u64 %off, %off, %base; add.u64 %off, %pDB, %off;\n"
"  ld.global.f32 %g, [%off]; neg.f32 %v, %invb; fma.rn.f32 %g, %v, %lp, %g; st.global.f32 [%off], %g;\n"
"NC: add.u64 %c, %c, 1; bra L5; DONE: ret;\n"
"}\n";
)C",
R"C(
static const char l001_ptx_part7[] =
".visible .entry k_transpose_bwd_f64(.param .u64 DO, .param .u64 DA, .param .u64 R, .param .u64 C) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %tot, %pR, %pC, %rr, %cc, %pDO, %pDA, %off; .reg .f64 %v, %g; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; mul.lo.u64 %tot, %pR, %pC; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  div.u64 %rr, %i, %pC; rem.u64 %cc, %i, %pC; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDA, [DA];\n"
"  mad.lo.u64 %off, %cc, %pR, %rr; shl.b64 %off, %off, 3; add.u64 %pDO, %pDO, %off; ld.global.f64 %v, [%pDO];\n"
"  shl.b64 %off, %i, 3; add.u64 %pDA, %pDA, %off; ld.global.f64 %g, [%pDA]; add.rn.f64 %g, %g, %v; st.global.f64 [%pDA], %g; DONE: ret;\n"
"}\n"
".visible .entry k_transpose_bwd_f32(.param .u64 DO, .param .u64 DA, .param .u64 R, .param .u64 C) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %tot, %pR, %pC, %rr, %cc, %pDO, %pDA, %off; .reg .f32 %v, %g; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; mul.lo.u64 %tot, %pR, %pC; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  div.u64 %rr, %i, %pC; rem.u64 %cc, %i, %pC; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDA, [DA];\n"
"  mad.lo.u64 %off, %cc, %pR, %rr; shl.b64 %off, %off, 2; add.u64 %pDO, %pDO, %off; ld.global.f32 %v, [%pDO];\n"
"  shl.b64 %off, %i, 2; add.u64 %pDA, %pDA, %off; ld.global.f32 %g, [%pDA]; add.rn.f32 %g, %g, %v; st.global.f32 [%pDA], %g; DONE: ret;\n"
"}\n"
".visible .entry k_softmax_bwd_f64(.param .u64 Y, .param .u64 DO, .param .u64 DA, .param .u64 R, .param .u64 C) {\n"
"  .reg .u32 %r<4>; .reg .u64 %row, %c, %pR, %pC, %base, %pY, %pDO, %pDA, %off; .reg .f64 %dot, %py, %dr, %g; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %row, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; setp.ge.u64 %p, %row, %pR; @%p bra DONE;\n"
"  ld.param.u64 %pY, [Y]; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDA, [DA];\n"
"  mul.lo.u64 %base, %row, %pC; shl.b64 %base, %base, 3; add.u64 %pY, %pY, %base; add.u64 %pDO, %pDO, %base; add.u64 %pDA, %pDA, %base;\n"
"  mov.f64 %dot, 0d0000000000000000; mov.u64 %c, 0;\n"
"L1: setp.ge.u64 %p, %c, %pC; @%p bra L2; shl.b64 %off, %c, 3;\n"
"  add.u64 %base, %pY, %off; ld.global.f64 %py, [%base]; add.u64 %base, %pDO, %off; ld.global.f64 %dr, [%base];\n"
"  fma.rn.f64 %dot, %dr, %py, %dot; add.u64 %c, %c, 1; bra L1;\n"
"L2: mov.u64 %c, 0;\n"
"L3: setp.ge.u64 %p, %c, %pC; @%p bra DONE; shl.b64 %off, %c, 3;\n"
"  add.u64 %base, %pY, %off; ld.global.f64 %py, [%base]; add.u64 %base, %pDO, %off; ld.global.f64 %dr, [%base];\n"
"  add.u64 %base, %pDA, %off; ld.global.f64 %g, [%base]; sub.rn.f64 %dr, %dr, %dot; fma.rn.f64 %g, %py, %dr, %g;\n"
"  st.global.f64 [%base], %g; add.u64 %c, %c, 1; bra L3; DONE: ret;\n"
"}\n"
".visible .entry k_softmax_bwd_f32(.param .u64 Y, .param .u64 DO, .param .u64 DA, .param .u64 R, .param .u64 C) {\n"
"  .reg .u32 %r<4>; .reg .u64 %row, %c, %pR, %pC, %base, %pY, %pDO, %pDA, %off; .reg .f32 %dot, %py, %dr, %g; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %row, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; setp.ge.u64 %p, %row, %pR; @%p bra DONE;\n"
"  ld.param.u64 %pY, [Y]; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDA, [DA];\n"
"  mul.lo.u64 %base, %row, %pC; shl.b64 %base, %base, 2; add.u64 %pY, %pY, %base; add.u64 %pDO, %pDO, %base; add.u64 %pDA, %pDA, %base;\n"
"  mov.f32 %dot, 0f00000000; mov.u64 %c, 0;\n"
"L1: setp.ge.u64 %p, %c, %pC; @%p bra L2; shl.b64 %off, %c, 2;\n"
"  add.u64 %base, %pY, %off; ld.global.f32 %py, [%base]; add.u64 %base, %pDO, %off; ld.global.f32 %dr, [%base];\n"
"  fma.rn.f32 %dot, %dr, %py, %dot; add.u64 %c, %c, 1; bra L1;\n"
"L2: mov.u64 %c, 0;\n"
"L3: setp.ge.u64 %p, %c, %pC; @%p bra DONE; shl.b64 %off, %c, 2;\n"
"  add.u64 %base, %pY, %off; ld.global.f32 %py, [%base]; add.u64 %base, %pDO, %off; ld.global.f32 %dr, [%base];\n"
"  add.u64 %base, %pDA, %off; ld.global.f32 %g, [%base]; sub.rn.f32 %dr, %dr, %dot; fma.rn.f32 %g, %py, %dr, %g;\n"
"  st.global.f32 [%base], %g; add.u64 %c, %c, 1; bra L3; DONE: ret;\n"
"}\n"
".visible .entry k_ln_bwd_f64(.param .u64 X, .param .u64 G, .param .u64 DO, .param .u64 DX, .param .u64 DG, .param .u64 DB, .param .u64 R, .param .u64 C, .param .f64 EPS, .param .u32 fX, .param .u32 fG, .param .u32 fB) {\n"
"  .reg .u32 %r<4>; .reg .u64 %row, %c, %pR, %pC, %base, %pX, %pG, %pDO, %pDX, %pDG, %pDB, %off, %addr;\n"
"  .reg .f64 %mean, %var, %inv, %eps, %fc, %v, %dr, %gv, %xh, %dxh, %s1, %s2, %co, %t; .reg .pred %p;\n"
"  ld.param.u64 %pX, [X]; ld.param.u64 %pG, [G]; ld.param.u64 %pDO, [DO];\n"
"  ld.param.u64 %pDX, [DX]; ld.param.u64 %pDG, [DG]; ld.param.u64 %pDB, [DB];\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; ld.param.f64 %eps, [EPS];\n"
"  ld.param.u32 %r1, [fX]; ld.param.u32 %r2, [fG]; ld.param.u32 %r3, [fB];\n"
"  cvt.rn.f64.u64 %fc, %pC; mov.u64 %row, 0;\n"
"LR: setp.ge.u64 %p, %row, %pR; @%p bra DONE; mul.lo.u64 %base, %row, %pC; shl.b64 %base, %base, 3;\n"
"  mov.f64 %mean, 0d0000000000000000; mov.u64 %c, 0;\n"
"L1: setp.ge.u64 %p, %c, %pC; @%p bra L2; shl.b64 %off, %c, 3; add.u64 %addr, %pX, %base; add.u64 %addr, %addr, %off;\n"
"  ld.global.f64 %v, [%addr]; add.rn.f64 %mean, %mean, %v; add.u64 %c, %c, 1; bra L1;\n"
"L2: div.rn.f64 %mean, %mean, %fc; mov.f64 %var, 0d0000000000000000; mov.u64 %c, 0;\n"
"L3: setp.ge.u64 %p, %c, %pC; @%p bra L4; shl.b64 %off, %c, 3; add.u64 %addr, %pX, %base; add.u64 %addr, %addr, %off;\n"
"  ld.global.f64 %v, [%addr]; sub.rn.f64 %t, %v, %mean; fma.rn.f64 %var, %t, %t, %var; add.u64 %c, %c, 1; bra L3;\n"
"L4: div.rn.f64 %var, %var, %fc; add.rn.f64 %var, %var, %eps; sqrt.rn.f64 %inv, %var; div.rn.f64 %inv, 0d3FF0000000000000, %inv;\n"
"  mov.f64 %s1, 0d0000000000000000; mov.f64 %s2, 0d0000000000000000; mov.u64 %c, 0;\n"
"L5: setp.ge.u64 %p, %c, %pC; @%p bra L6; shl.b64 %off, %c, 3;\n"
"  add.u64 %addr, %pX, %base; add.u64 %addr, %addr, %off; ld.global.f64 %v, [%addr];\n"
"  add.u64 %addr, %pDO, %base; add.u64 %addr, %addr, %off; ld.global.f64 %dr, [%addr];\n"
"  add.u64 %addr, %pG, %off; ld.global.f64 %gv, [%addr];\n"
"  sub.rn.f64 %xh, %v, %mean; mul.rn.f64 %xh, %xh, %inv; mul.rn.f64 %dxh, %dr, %gv;\n"
"  add.rn.f64 %s1, %s1, %dxh; fma.rn.f64 %s2, %dxh, %xh, %s2;\n"
"  setp.ne.u32 %p, %r2, 0; @%p add.u64 %addr, %pDG, %off; @%p ld.global.f64 %t, [%addr]; @%p fma.rn.f64 %t, %dr, %xh, %t; @%p st.global.f64 [%addr], %t;\n"
"  setp.ne.u32 %p, %r3, 0; @%p add.u64 %addr, %pDB, %off; @%p ld.global.f64 %t, [%addr]; @%p add.rn.f64 %t, %t, %dr; @%p st.global.f64 [%addr], %t;\n"
"  add.u64 %c, %c, 1; bra L5;\n"
"L6: setp.eq.u32 %p, %r1, 0; @%p bra NR; div.rn.f64 %co, %inv, %fc; mov.u64 %c, 0;\n"
"L7: setp.ge.u64 %p, %c, %pC; @%p bra NR; shl.b64 %off, %c, 3;\n"
"  add.u64 %addr, %pX, %base; add.u64 %addr, %addr, %off; ld.global.f64 %v, [%addr];\n"
"  add.u64 %addr, %pDO, %base; add.u64 %addr, %addr, %off; ld.global.f64 %dr, [%addr];\n"
"  add.u64 %addr, %pG, %off; ld.global.f64 %gv, [%addr];\n"
"  sub.rn.f64 %xh, %v, %mean; mul.rn.f64 %xh, %xh, %inv; mul.rn.f64 %dxh, %dr, %gv;\n"
"  mul.rn.f64 %t, %fc, %dxh; sub.rn.f64 %t, %t, %s1; mul.rn.f64 %v, %xh, %s2; sub.rn.f64 %t, %t, %v;\n"
"  add.u64 %addr, %pDX, %base; add.u64 %addr, %addr, %off; ld.global.f64 %v, [%addr]; fma.rn.f64 %v, %co, %t, %v; st.global.f64 [%addr], %v;\n"
"  add.u64 %c, %c, 1; bra L7;\n"
"NR: add.u64 %row, %row, 1; bra LR; DONE: ret;\n"
"}\n";
)C",
R"C(
static const char l001_ptx_part8[] =
".visible .entry k_ln_bwd_f32(.param .u64 X, .param .u64 G, .param .u64 DO, .param .u64 DX, .param .u64 DG, .param .u64 DB, .param .u64 R, .param .u64 C, .param .f64 EPS, .param .u32 fX, .param .u32 fG, .param .u32 fB) {\n"
"  .reg .u32 %r<4>; .reg .u64 %row, %c, %pR, %pC, %base, %pX, %pG, %pDO, %pDX, %pDG, %pDB, %off, %addr;\n"
"  .reg .f32 %vf, %drf, %gvf, %tf; .reg .f64 %mean, %var, %inv, %eps, %fc, %v, %dr, %gv, %xh, %dxh, %s1, %s2, %co, %t; .reg .pred %p;\n"
"  ld.param.u64 %pX, [X]; ld.param.u64 %pG, [G]; ld.param.u64 %pDO, [DO];\n"
"  ld.param.u64 %pDX, [DX]; ld.param.u64 %pDG, [DG]; ld.param.u64 %pDB, [DB];\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC, [C]; ld.param.f64 %eps, [EPS];\n"
"  ld.param.u32 %r1, [fX]; ld.param.u32 %r2, [fG]; ld.param.u32 %r3, [fB];\n"
"  cvt.rn.f64.u64 %fc, %pC; mov.u64 %row, 0;\n"
"LR: setp.ge.u64 %p, %row, %pR; @%p bra DONE; mul.lo.u64 %base, %row, %pC; shl.b64 %base, %base, 2;\n"
"  mov.f64 %mean, 0d0000000000000000; mov.u64 %c, 0;\n"
"L1: setp.ge.u64 %p, %c, %pC; @%p bra L2; shl.b64 %off, %c, 2; add.u64 %addr, %pX, %base; add.u64 %addr, %addr, %off;\n"
"  ld.global.f32 %vf, [%addr]; cvt.f64.f32 %v, %vf; add.rn.f64 %mean, %mean, %v; add.u64 %c, %c, 1; bra L1;\n"
"L2: div.rn.f64 %mean, %mean, %fc; mov.f64 %var, 0d0000000000000000; mov.u64 %c, 0;\n"
"L3: setp.ge.u64 %p, %c, %pC; @%p bra L4; shl.b64 %off, %c, 2; add.u64 %addr, %pX, %base; add.u64 %addr, %addr, %off;\n"
"  ld.global.f32 %vf, [%addr]; cvt.f64.f32 %v, %vf; sub.rn.f64 %t, %v, %mean; fma.rn.f64 %var, %t, %t, %var; add.u64 %c, %c, 1; bra L3;\n"
"L4: div.rn.f64 %var, %var, %fc; add.rn.f64 %var, %var, %eps; sqrt.rn.f64 %inv, %var; div.rn.f64 %inv, 0d3FF0000000000000, %inv;\n"
"  mov.f64 %s1, 0d0000000000000000; mov.f64 %s2, 0d0000000000000000; mov.u64 %c, 0;\n"
"L5: setp.ge.u64 %p, %c, %pC; @%p bra L6; shl.b64 %off, %c, 2;\n"
"  add.u64 %addr, %pX, %base; add.u64 %addr, %addr, %off; ld.global.f32 %vf, [%addr]; cvt.f64.f32 %v, %vf;\n"
"  add.u64 %addr, %pDO, %base; add.u64 %addr, %addr, %off; ld.global.f32 %drf, [%addr]; cvt.f64.f32 %dr, %drf;\n"
"  add.u64 %addr, %pG, %off; ld.global.f32 %gvf, [%addr]; cvt.f64.f32 %gv, %gvf;\n"
"  sub.rn.f64 %xh, %v, %mean; mul.rn.f64 %xh, %xh, %inv; mul.rn.f64 %dxh, %dr, %gv;\n"
"  add.rn.f64 %s1, %s1, %dxh; fma.rn.f64 %s2, %dxh, %xh, %s2;\n"
"  setp.ne.u32 %p, %r2, 0; @%p add.u64 %addr, %pDG, %off; @%p ld.global.f32 %tf, [%addr]; @%p mul.rn.f64 %t, %dr, %xh; @%p cvt.rn.f32.f64 %vf, %t; @%p add.rn.f32 %tf, %tf, %vf; @%p st.global.f32 [%addr], %tf;\n"
"  setp.ne.u32 %p, %r3, 0; @%p add.u64 %addr, %pDB, %off; @%p ld.global.f32 %tf, [%addr]; @%p add.rn.f32 %tf, %tf, %drf; @%p st.global.f32 [%addr], %tf;\n"
"  add.u64 %c, %c, 1; bra L5;\n"
"L6: setp.eq.u32 %p, %r1, 0; @%p bra NR; div.rn.f64 %co, %inv, %fc; mov.u64 %c, 0;\n"
"L7: setp.ge.u64 %p, %c, %pC; @%p bra NR; shl.b64 %off, %c, 2;\n"
"  add.u64 %addr, %pX, %base; add.u64 %addr, %addr, %off; ld.global.f32 %vf, [%addr]; cvt.f64.f32 %v, %vf;\n"
"  add.u64 %addr, %pDO, %base; add.u64 %addr, %addr, %off; ld.global.f32 %drf, [%addr]; cvt.f64.f32 %dr, %drf;\n"
"  add.u64 %addr, %pG, %off; ld.global.f32 %gvf, [%addr]; cvt.f64.f32 %gv, %gvf;\n"
"  sub.rn.f64 %xh, %v, %mean; mul.rn.f64 %xh, %xh, %inv; mul.rn.f64 %dxh, %dr, %gv;\n"
"  mul.rn.f64 %t, %fc, %dxh; sub.rn.f64 %t, %t, %s1; mul.rn.f64 %v, %xh, %s2; sub.rn.f64 %t, %t, %v; mul.rn.f64 %t, %co, %t;\n"
"  cvt.rn.f32.f64 %tf, %t; add.u64 %addr, %pDX, %base; add.u64 %addr, %addr, %off; ld.global.f32 %vf, [%addr]; add.rn.f32 %vf, %vf, %tf; st.global.f32 [%addr], %vf;\n"
"  add.u64 %c, %c, 1; bra L7;\n"
"NR: add.u64 %row, %row, 1; bra LR; DONE: ret;\n"
"}\n"
".visible .entry k_embed_bwd_f64(.param .u64 IDS, .param .u64 DO, .param .u64 DT, .param .u64 L, .param .u64 D) {\n"
"  .reg .u32 %r<4>; .reg .u64 %d, %t, %pL, %pD, %rid, %pIDS, %pDO, %pDT, %off; .reg .f64 %v, %g; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %d, %r1;\n"
"  ld.param.u64 %pL, [L]; ld.param.u64 %pD, [D]; setp.ge.u64 %p, %d, %pD; @%p bra DONE;\n"
"  ld.param.u64 %pIDS, [IDS]; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDT, [DT]; mov.u64 %t, 0;\n"
"L0: setp.ge.u64 %p, %t, %pL; @%p bra DONE;\n"
"  shl.b64 %off, %t, 3; add.u64 %off, %pIDS, %off; ld.global.u64 %rid, [%off];\n"
"  mad.lo.u64 %off, %t, %pD, %d; shl.b64 %off, %off, 3; add.u64 %off, %pDO, %off; ld.global.f64 %v, [%off];\n"
"  mad.lo.u64 %off, %rid, %pD, %d; shl.b64 %off, %off, 3; add.u64 %off, %pDT, %off;\n"
"  ld.global.f64 %g, [%off]; add.rn.f64 %g, %g, %v; st.global.f64 [%off], %g; add.u64 %t, %t, 1; bra L0; DONE: ret;\n"
"}\n"
".visible .entry k_embed_bwd_f32(.param .u64 IDS, .param .u64 DO, .param .u64 DT, .param .u64 L, .param .u64 D) {\n"
"  .reg .u32 %r<4>; .reg .u64 %d, %t, %pL, %pD, %rid, %pIDS, %pDO, %pDT, %off; .reg .f32 %v, %g; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %d, %r1;\n"
"  ld.param.u64 %pL, [L]; ld.param.u64 %pD, [D]; setp.ge.u64 %p, %d, %pD; @%p bra DONE;\n"
"  ld.param.u64 %pIDS, [IDS]; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDT, [DT]; mov.u64 %t, 0;\n"
"L0: setp.ge.u64 %p, %t, %pL; @%p bra DONE;\n"
"  shl.b64 %off, %t, 3; add.u64 %off, %pIDS, %off; ld.global.u64 %rid, [%off];\n"
"  mad.lo.u64 %off, %t, %pD, %d; shl.b64 %off, %off, 2; add.u64 %off, %pDO, %off; ld.global.f32 %v, [%off];\n"
"  mad.lo.u64 %off, %rid, %pD, %d; shl.b64 %off, %off, 2; add.u64 %off, %pDT, %off;\n"
"  ld.global.f32 %g, [%off]; add.rn.f32 %g, %g, %v; st.global.f32 [%off], %g; add.u64 %t, %t, 1; bra L0; DONE: ret;\n"
"}\n"
".visible .entry k_slice_bwd_f64(.param .u64 DO, .param .u64 DA, .param .u64 R, .param .u64 SC, .param .u64 S, .param .u64 W) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %tot, %pR, %pSC, %pS, %pW, %rr, %cc, %pDO, %pDA, %off; .reg .f64 %v, %g; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pW, [W]; mul.lo.u64 %tot, %pR, %pW; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  div.u64 %rr, %i, %pW; rem.u64 %cc, %i, %pW; ld.param.u64 %pSC, [SC]; ld.param.u64 %pS, [S]; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDA, [DA];\n"
"  shl.b64 %off, %i, 3; add.u64 %pDO, %pDO, %off; ld.global.f64 %v, [%pDO];\n"
"  add.u64 %cc, %cc, %pS; mad.lo.u64 %off, %rr, %pSC, %cc; shl.b64 %off, %off, 3; add.u64 %pDA, %pDA, %off;\n"
"  ld.global.f64 %g, [%pDA]; add.rn.f64 %g, %g, %v; st.global.f64 [%pDA], %g; DONE: ret;\n"
"}\n"
".visible .entry k_slice_bwd_f32(.param .u64 DO, .param .u64 DA, .param .u64 R, .param .u64 SC, .param .u64 S, .param .u64 W) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %tot, %pR, %pSC, %pS, %pW, %rr, %cc, %pDO, %pDA, %off; .reg .f32 %v, %g; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pW, [W]; mul.lo.u64 %tot, %pR, %pW; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  div.u64 %rr, %i, %pW; rem.u64 %cc, %i, %pW; ld.param.u64 %pSC, [SC]; ld.param.u64 %pS, [S]; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDA, [DA];\n"
"  shl.b64 %off, %i, 2; add.u64 %pDO, %pDO, %off; ld.global.f32 %v, [%pDO];\n"
"  add.u64 %cc, %cc, %pS; mad.lo.u64 %off, %rr, %pSC, %cc; shl.b64 %off, %off, 2; add.u64 %pDA, %pDA, %off;\n"
"  ld.global.f32 %g, [%pDA]; add.rn.f32 %g, %g, %v; st.global.f32 [%pDA], %g; DONE: ret;\n"
"}\n";
)C",
R"C(
static const char l001_ptx_part9[] =
".visible .entry k_concat_bwd_f64(.param .u64 DO, .param .u64 DA, .param .u64 DB, .param .u64 R, .param .u64 C1, .param .u64 C2, .param .u32 fA, .param .u32 fB) {\n"
"  .reg .u32 %r<6>; .reg .u64 %i, %tot, %pR, %pC1, %pC2, %pC, %rr, %cc, %pDO, %pDA, %pDB, %off; .reg .f64 %v, %g; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC1, [C1]; ld.param.u64 %pC2, [C2]; add.u64 %pC, %pC1, %pC2;\n"
"  mul.lo.u64 %tot, %pR, %pC; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  div.u64 %rr, %i, %pC; rem.u64 %cc, %i, %pC; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDA, [DA]; ld.param.u64 %pDB, [DB];\n"
"  ld.param.u32 %r4, [fA]; ld.param.u32 %r5, [fB]; shl.b64 %off, %i, 3; add.u64 %pDO, %pDO, %off; ld.global.f64 %v, [%pDO];\n"
"  setp.lt.u64 %p, %cc, %pC1; @%p bra LA;\n"
"  setp.eq.u32 %p, %r5, 0; @%p bra DONE; sub.u64 %cc, %cc, %pC1; mad.lo.u64 %off, %rr, %pC2, %cc; shl.b64 %off, %off, 3;\n"
"  add.u64 %pDB, %pDB, %off; ld.global.f64 %g, [%pDB]; add.rn.f64 %g, %g, %v; st.global.f64 [%pDB], %g; bra DONE;\n"
"LA: setp.eq.u32 %p, %r4, 0; @%p bra DONE; mad.lo.u64 %off, %rr, %pC1, %cc; shl.b64 %off, %off, 3;\n"
"  add.u64 %pDA, %pDA, %off; ld.global.f64 %g, [%pDA]; add.rn.f64 %g, %g, %v; st.global.f64 [%pDA], %g; DONE: ret;\n"
"}\n"
".visible .entry k_concat_bwd_f32(.param .u64 DO, .param .u64 DA, .param .u64 DB, .param .u64 R, .param .u64 C1, .param .u64 C2, .param .u32 fA, .param .u32 fB) {\n"
"  .reg .u32 %r<6>; .reg .u64 %i, %tot, %pR, %pC1, %pC2, %pC, %rr, %cc, %pDO, %pDA, %pDB, %off; .reg .f32 %v, %g; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %pR, [R]; ld.param.u64 %pC1, [C1]; ld.param.u64 %pC2, [C2]; add.u64 %pC, %pC1, %pC2;\n"
"  mul.lo.u64 %tot, %pR, %pC; setp.ge.u64 %p, %i, %tot; @%p bra DONE;\n"
"  div.u64 %rr, %i, %pC; rem.u64 %cc, %i, %pC; ld.param.u64 %pDO, [DO]; ld.param.u64 %pDA, [DA]; ld.param.u64 %pDB, [DB];\n"
"  ld.param.u32 %r4, [fA]; ld.param.u32 %r5, [fB]; shl.b64 %off, %i, 2; add.u64 %pDO, %pDO, %off; ld.global.f32 %v, [%pDO];\n"
"  setp.lt.u64 %p, %cc, %pC1; @%p bra LA;\n"
"  setp.eq.u32 %p, %r5, 0; @%p bra DONE; sub.u64 %cc, %cc, %pC1; mad.lo.u64 %off, %rr, %pC2, %cc; shl.b64 %off, %off, 2;\n"
"  add.u64 %pDB, %pDB, %off; ld.global.f32 %g, [%pDB]; add.rn.f32 %g, %g, %v; st.global.f32 [%pDB], %g; bra DONE;\n"
"LA: setp.eq.u32 %p, %r4, 0; @%p bra DONE; mad.lo.u64 %off, %rr, %pC1, %cc; shl.b64 %off, %off, 2;\n"
"  add.u64 %pDA, %pDA, %off; ld.global.f32 %g, [%pDA]; add.rn.f32 %g, %g, %v; st.global.f32 [%pDA], %g; DONE: ret;\n"
"}\n"
".visible .entry k_adamw_f64(.param .u64 P, .param .u64 G, .param .u64 M, .param .u64 V, .param .u64 N, .param .u32 hasG, .param .f64 LR, .param .f64 B1, .param .f64 B2, .param .f64 BC1, .param .f64 BC2, .param .f64 EPS, .param .f64 DEC) {\n"
"  .reg .u32 %r<5>; .reg .u64 %i, %n, %pP, %pG, %pM, %pV, %off;\n"
"  .reg .f64 %pv, %gv, %mv, %vv, %lr, %b1, %b2, %bc1, %bc2, %eps, %dec, %ob1, %ob2, %mh, %vh, %t; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pP, [P]; ld.param.u64 %pG, [G]; ld.param.u64 %pM, [M]; ld.param.u64 %pV, [V]; ld.param.u32 %r4, [hasG];\n"
"  ld.param.f64 %lr, [LR]; ld.param.f64 %b1, [B1]; ld.param.f64 %b2, [B2];\n"
"  ld.param.f64 %bc1, [BC1]; ld.param.f64 %bc2, [BC2]; ld.param.f64 %eps, [EPS]; ld.param.f64 %dec, [DEC];\n"
"  shl.b64 %off, %i, 3; add.u64 %pP, %pP, %off; add.u64 %pM, %pM, %off; add.u64 %pV, %pV, %off;\n"
"  mov.f64 %gv, 0d0000000000000000; setp.ne.u32 %p, %r4, 0; @%p add.u64 %pG, %pG, %off; @%p ld.global.f64 %gv, [%pG];\n"
"  ld.global.f64 %pv, [%pP]; ld.global.f64 %mv, [%pM]; ld.global.f64 %vv, [%pV];\n"
"  sub.rn.f64 %ob1, 0d3FF0000000000000, %b1; sub.rn.f64 %ob2, 0d3FF0000000000000, %b2;\n"
"  mul.rn.f64 %mv, %b1, %mv; fma.rn.f64 %mv, %ob1, %gv, %mv; st.global.f64 [%pM], %mv;\n"
"  mul.rn.f64 %t, %gv, %gv; mul.rn.f64 %vv, %b2, %vv; fma.rn.f64 %vv, %ob2, %t, %vv; st.global.f64 [%pV], %vv;\n"
"  div.rn.f64 %mh, %mv, %bc1; div.rn.f64 %vh, %vv, %bc2; sqrt.rn.f64 %vh, %vh; add.rn.f64 %vh, %vh, %eps;\n"
"  div.rn.f64 %t, %mh, %vh; mul.rn.f64 %pv, %pv, %dec; mul.rn.f64 %t, %lr, %t; sub.rn.f64 %pv, %pv, %t; st.global.f64 [%pP], %pv; DONE: ret;\n"
"}\n"
".visible .entry k_adamw_f32(.param .u64 P, .param .u64 G, .param .u64 M, .param .u64 V, .param .u64 N, .param .u32 hasG, .param .f64 LR, .param .f64 B1, .param .f64 B2, .param .f64 BC1, .param .f64 BC2, .param .f64 EPS, .param .f64 DEC) {\n"
"  .reg .u32 %r<5>; .reg .u64 %i, %n, %pP, %pG, %pM, %pV, %off; .reg .f32 %pf, %gf, %mf, %vf;\n"
"  .reg .f64 %pv, %gv, %mv, %vv, %lr, %b1, %b2, %bc1, %bc2, %eps, %dec, %ob1, %ob2, %mh, %vh, %t; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pP, [P]; ld.param.u64 %pG, [G]; ld.param.u64 %pM, [M]; ld.param.u64 %pV, [V]; ld.param.u32 %r4, [hasG];\n"
"  ld.param.f64 %lr, [LR]; ld.param.f64 %b1, [B1]; ld.param.f64 %b2, [B2];\n"
"  ld.param.f64 %bc1, [BC1]; ld.param.f64 %bc2, [BC2]; ld.param.f64 %eps, [EPS]; ld.param.f64 %dec, [DEC];\n"
"  shl.b64 %off, %i, 2; add.u64 %pP, %pP, %off; add.u64 %pM, %pM, %off; add.u64 %pV, %pV, %off;\n"
"  mov.f32 %gf, 0f00000000; setp.ne.u32 %p, %r4, 0; @%p add.u64 %pG, %pG, %off; @%p ld.global.f32 %gf, [%pG];\n"
"  ld.global.f32 %pf, [%pP]; ld.global.f32 %mf, [%pM]; ld.global.f32 %vf, [%pV];\n"
"  cvt.f64.f32 %pv, %pf; cvt.f64.f32 %gv, %gf; cvt.f64.f32 %mv, %mf; cvt.f64.f32 %vv, %vf;\n"
"  sub.rn.f64 %ob1, 0d3FF0000000000000, %b1; sub.rn.f64 %ob2, 0d3FF0000000000000, %b2;\n"
"  mul.rn.f64 %mv, %b1, %mv; fma.rn.f64 %mv, %ob1, %gv, %mv; cvt.rn.f32.f64 %mf, %mv; st.global.f32 [%pM], %mf;\n"
"  mul.rn.f64 %t, %gv, %gv; mul.rn.f64 %vv, %b2, %vv; fma.rn.f64 %vv, %ob2, %t, %vv; cvt.rn.f32.f64 %vf, %vv; st.global.f32 [%pV], %vf;\n"
"  div.rn.f64 %mh, %mv, %bc1; div.rn.f64 %vh, %vv, %bc2; sqrt.rn.f64 %vh, %vh; add.rn.f64 %vh, %vh, %eps;\n"
"  div.rn.f64 %t, %mh, %vh; mul.rn.f64 %pv, %pv, %dec; mul.rn.f64 %t, %lr, %t; sub.rn.f64 %pv, %pv, %t; cvt.rn.f32.f64 %pf, %pv; st.global.f32 [%pP], %pf; DONE: ret;\n"
"}\n"
".visible .entry k_gnorm_f64(.param .u64 G, .param .u64 O, .param .u64 N) {\n"
"  .reg .u64 %i, %n, %pG, %pO, %off; .reg .f64 %sc, %ss, %v, %r; .reg .pred %p;\n"
"  ld.param.u64 %pG, [G]; ld.param.u64 %pO, [O]; ld.param.u64 %n, [N];\n"
"  mov.f64 %sc, 0d0000000000000000; mov.f64 %ss, 0d3FF0000000000000; mov.u64 %i, 0;\n"
"L0: setp.ge.u64 %p, %i, %n; @%p bra FIN; shl.b64 %off, %i, 3; add.u64 %off, %pG, %off; ld.global.f64 %v, [%off]; abs.f64 %v, %v;\n"
"  testp.finite.f64 %p, %v; @!%p st.global.f64 [%pO], %v; @!%p ret;\n"
"  setp.gt.f64 %p, %v, %sc; @%p bra BIG;\n"
"  setp.gt.f64 %p, %v, 0d0000000000000000; @!%p bra NX; div.rn.f64 %r, %v, %sc; fma.rn.f64 %ss, %r, %r, %ss; bra NX;\n"
"BIG: div.rn.f64 %r, %sc, %v; mul.rn.f64 %r, %r, %r; fma.rn.f64 %ss, %ss, %r, 0d3FF0000000000000; mov.f64 %sc, %v;\n"
"NX: add.u64 %i, %i, 1; bra L0;\n"
"FIN: sqrt.rn.f64 %ss, %ss; mul.rn.f64 %sc, %sc, %ss; st.global.f64 [%pO], %sc; ret;\n"
"}\n"
".visible .entry k_gnorm_f32(.param .u64 G, .param .u64 O, .param .u64 N) {\n"
"  .reg .u64 %i, %n, %pG, %pO, %off; .reg .f32 %vf; .reg .f64 %sc, %ss, %v, %r; .reg .pred %p;\n"
"  ld.param.u64 %pG, [G]; ld.param.u64 %pO, [O]; ld.param.u64 %n, [N];\n"
"  mov.f64 %sc, 0d0000000000000000; mov.f64 %ss, 0d3FF0000000000000; mov.u64 %i, 0;\n"
"L0: setp.ge.u64 %p, %i, %n; @%p bra FIN; shl.b64 %off, %i, 2; add.u64 %off, %pG, %off; ld.global.f32 %vf, [%off]; cvt.f64.f32 %v, %vf; abs.f64 %v, %v;\n"
"  testp.finite.f64 %p, %v; @!%p st.global.f64 [%pO], %v; @!%p ret;\n"
"  setp.gt.f64 %p, %v, %sc; @%p bra BIG;\n"
"  setp.gt.f64 %p, %v, 0d0000000000000000; @!%p bra NX; div.rn.f64 %r, %v, %sc; fma.rn.f64 %ss, %r, %r, %ss; bra NX;\n"
"BIG: div.rn.f64 %r, %sc, %v; mul.rn.f64 %r, %r, %r; fma.rn.f64 %ss, %ss, %r, 0d3FF0000000000000; mov.f64 %sc, %v;\n"
"NX: add.u64 %i, %i, 1; bra L0;\n"
"FIN: sqrt.rn.f64 %ss, %ss; mul.rn.f64 %sc, %sc, %ss; st.global.f64 [%pO], %sc; ret;\n"
"}\n"
".visible .entry k_scale_ip_f64(.param .u64 G, .param .u64 N, .param .f64 SC) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %n, %pG, %off; .reg .f64 %v, %s; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pG, [G]; ld.param.f64 %s, [SC]; shl.b64 %off, %i, 3; add.u64 %pG, %pG, %off;\n"
"  ld.global.f64 %v, [%pG]; mul.rn.f64 %v, %v, %s; st.global.f64 [%pG], %v; DONE: ret;\n"
"}\n"
".visible .entry k_scale_ip_f32(.param .u64 G, .param .u64 N, .param .f64 SC) {\n"
"  .reg .u32 %r<4>; .reg .u64 %i, %n, %pG, %off; .reg .f32 %vf; .reg .f64 %v, %s; .reg .pred %p;\n"
"  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x; mad.lo.u32 %r1, %r1, %r2, %r3; cvt.u64.u32 %i, %r1;\n"
"  ld.param.u64 %n, [N]; setp.ge.u64 %p, %i, %n; @%p bra DONE;\n"
"  ld.param.u64 %pG, [G]; ld.param.f64 %s, [SC]; shl.b64 %off, %i, 2; add.u64 %pG, %pG, %off;\n"
"  ld.global.f32 %vf, [%pG]; cvt.f64.f32 %v, %vf; mul.rn.f64 %v, %v, %s; cvt.rn.f32.f64 %vf, %v; st.global.f32 [%pG], %vf; DONE: ret;\n"
"}\n";
)C",
R"C(
static void l001_cuda_shutdown(void) {
    if (l001_cuda_g.mod && l001_cuda_g.cuModuleUnload) {
        (void)l001_cuda_g.cuModuleUnload(l001_cuda_g.mod);
        l001_cuda_g.mod = NULL;
    }
    if (l001_cuda_g.ctx && l001_cuda_g.cuCtxDestroy) {
        (void)l001_cuda_g.cuCtxDestroy(l001_cuda_g.ctx);
        l001_cuda_g.ctx = NULL;
    }
}

static int l001_cuda_init(void) {
    if (l001_cuda_g.initialized) return l001_cuda_g.available;
    l001_cuda_g.initialized = 1;
    l001_cuda_g.available = 0;
    l001_cuda_lib_t lib = l001_cuda_dlopen();
    if (!lib) return 0;
    l001_cuda_g.lib = lib;
    *(void **)(&l001_cuda_g.cuInit) = l001_cuda_dlsym(lib, "cuInit");
    *(void **)(&l001_cuda_g.cuDeviceGetCount) = l001_cuda_dlsym(lib, "cuDeviceGetCount");
    *(void **)(&l001_cuda_g.cuDeviceGet) = l001_cuda_dlsym(lib, "cuDeviceGet");
    *(void **)(&l001_cuda_g.cuCtxCreate) = l001_cuda_dlsym(lib, "cuCtxCreate_v2");
    *(void **)(&l001_cuda_g.cuCtxDestroy) = l001_cuda_dlsym(lib, "cuCtxDestroy_v2");
    *(void **)(&l001_cuda_g.cuCtxSynchronize) = l001_cuda_dlsym(lib, "cuCtxSynchronize");
    *(void **)(&l001_cuda_g.cuMemAlloc) = l001_cuda_dlsym(lib, "cuMemAlloc_v2");
    *(void **)(&l001_cuda_g.cuMemFree) = l001_cuda_dlsym(lib, "cuMemFree_v2");
    *(void **)(&l001_cuda_g.cuMemsetD8) = l001_cuda_dlsym(lib, "cuMemsetD8_v2");
    *(void **)(&l001_cuda_g.cuMemcpyHtoD) = l001_cuda_dlsym(lib, "cuMemcpyHtoD_v2");
    *(void **)(&l001_cuda_g.cuMemcpyDtoH) = l001_cuda_dlsym(lib, "cuMemcpyDtoH_v2");
    *(void **)(&l001_cuda_g.cuMemcpyDtoD) = l001_cuda_dlsym(lib, "cuMemcpyDtoD_v2");
    *(void **)(&l001_cuda_g.cuModuleLoadData) = l001_cuda_dlsym(lib, "cuModuleLoadData");
    *(void **)(&l001_cuda_g.cuModuleUnload) = l001_cuda_dlsym(lib, "cuModuleUnload");
    *(void **)(&l001_cuda_g.cuModuleGetFunction) = l001_cuda_dlsym(lib, "cuModuleGetFunction");
    *(void **)(&l001_cuda_g.cuLaunchKernel) = l001_cuda_dlsym(lib, "cuLaunchKernel");
    if (!l001_cuda_g.cuInit || !l001_cuda_g.cuDeviceGetCount || !l001_cuda_g.cuDeviceGet ||
        !l001_cuda_g.cuCtxCreate || !l001_cuda_g.cuCtxDestroy || !l001_cuda_g.cuCtxSynchronize ||
        !l001_cuda_g.cuMemAlloc || !l001_cuda_g.cuMemFree || !l001_cuda_g.cuMemsetD8 ||
        !l001_cuda_g.cuMemcpyHtoD || !l001_cuda_g.cuMemcpyDtoH || !l001_cuda_g.cuMemcpyDtoD ||
        !l001_cuda_g.cuModuleLoadData || !l001_cuda_g.cuModuleUnload ||
        !l001_cuda_g.cuModuleGetFunction || !l001_cuda_g.cuLaunchKernel)
        return 0;
    if (l001_cuda_g.cuInit(0) != 0) return 0;
    int count = 0;
    if (l001_cuda_g.cuDeviceGetCount(&count) != 0 || count <= 0) return 0;
    l001_cu_device dev = 0;
    if (l001_cuda_g.cuDeviceGet(&dev, 0) != 0) return 0;
    if (l001_cuda_g.cuCtxCreate(&l001_cuda_g.ctx, 0, dev) != 0) return 0;
    const char *parts[10] = {
        l001_ptx_part0, l001_ptx_part1, l001_ptx_part2, l001_ptx_part3, l001_ptx_part4,
        l001_ptx_part5, l001_ptx_part6, l001_ptx_part7, l001_ptx_part8, l001_ptx_part9
    };
    size_t total = 0;
    for (int i = 0; i < 10; ++i) total += strlen(parts[i]);
    char *ptx = (char *)malloc(total + 1);
    if (!ptx) { l001_cuda_shutdown(); return 0; }
    size_t pos = 0;
    for (int i = 0; i < 10; ++i) {
        size_t n = strlen(parts[i]);
        memcpy(ptx + pos, parts[i], n);
        pos += n;
    }
    ptx[total] = '\0';
    l001_cu_result lr = l001_cuda_g.cuModuleLoadData(&l001_cuda_g.mod, ptx);
    free(ptx);
    if (lr != 0) { l001_cuda_shutdown(); return 0; }
    for (int i = 0; i < L001_CK_COUNT; ++i) {
        if (l001_cuda_g.cuModuleGetFunction(&l001_cuda_g.fn[i], l001_cuda_g.mod, l001_cuda_kernel_names[i]) != 0) {
            l001_cuda_shutdown();
            return 0;
        }
    }
    (void)atexit(l001_cuda_shutdown);
    l001_cuda_g.available = 1;
#ifdef L001_TEST_TENSOR_BACKEND_TRACE
    fprintf(stderr, "tensor_device_backend:cuda\n");
#endif
    return 1;
}

static int l001_cuda_alloc_bytes(size_t bytes, uint64_t *out_ptr) {
    *out_ptr = 0;
    if (!l001_cuda_init()) return L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
#ifdef L001_TEST_TENSOR_DEVICE_FAIL_ALLOC
    return L001_TENSOR_ERR_DEVICE_EXEC_FAILED;
#endif
    l001_cu_devptr p = 0;
    if (l001_cuda_g.cuMemAlloc(&p, bytes ? bytes : 8) != 0) return L001_TENSOR_ERR_DEVICE_EXEC_FAILED;
#ifdef L001_TEST_TENSOR_DEVICE_TRACE
    fprintf(stderr, "device_alloc:%zu\n", bytes);
#endif
    *out_ptr = (uint64_t)p;
    return -1;
}

static void l001_cuda_free_buffer(uint64_t ptr, size_t bytes) {
    if (!ptr || !l001_cuda_g.available || !l001_cuda_g.ctx) return;
    (void)l001_cuda_g.cuMemFree((l001_cu_devptr)ptr);
#ifdef L001_TEST_TENSOR_DEVICE_TRACE
    fprintf(stderr, "device_free:%zu\n", bytes);
#else
    (void)bytes;
#endif
}

static int l001_cuda_copy_h2d(uint64_t dst, const void *src, size_t bytes) {
    if (!bytes) return -1;
    return l001_cuda_g.cuMemcpyHtoD((l001_cu_devptr)dst, src, bytes) == 0 ? -1 : L001_TENSOR_ERR_DEVICE_EXEC_FAILED;
}
static int l001_cuda_copy_d2h(void *dst, uint64_t src, size_t bytes) {
    if (!bytes) return -1;
    return l001_cuda_g.cuMemcpyDtoH(dst, (l001_cu_devptr)src, bytes) == 0 ? -1 : L001_TENSOR_ERR_DEVICE_EXEC_FAILED;
}
static int l001_cuda_copy_d2d(uint64_t dst, uint64_t src, size_t bytes) {
    if (!bytes) return -1;
    return l001_cuda_g.cuMemcpyDtoD((l001_cu_devptr)dst, (l001_cu_devptr)src, bytes) == 0 ? -1 : L001_TENSOR_ERR_DEVICE_EXEC_FAILED;
}
static int l001_cuda_zero_buffer(uint64_t ptr, size_t bytes) {
    if (!bytes) return -1;
    return l001_cuda_g.cuMemsetD8((l001_cu_devptr)ptr, 0, bytes) == 0 ? -1 : L001_TENSOR_ERR_DEVICE_EXEC_FAILED;
}
static int l001_cuda_sync(void) {
    return l001_cuda_g.cuCtxSynchronize() == 0 ? -1 : L001_TENSOR_ERR_DEVICE_EXEC_FAILED;
}

static const l001_tensor_device_ops *l001_tensor_gpu_ops(void) {
    static const l001_tensor_device_ops ops = {
        "cuda", l001_cuda_init, l001_cuda_alloc_bytes, l001_cuda_free_buffer,
        l001_cuda_copy_h2d, l001_cuda_copy_d2h, l001_cuda_copy_d2d,
        l001_cuda_zero_buffer, l001_cuda_sync
    };
    return &ops;
}

static int l001_cuda_launch1d(int kid, size_t n, void **params) {
    if (!n) return -1;
    unsigned bx = 256U;
    unsigned gx = (unsigned)((n + bx - 1U) / bx);
    if (l001_cuda_g.cuLaunchKernel(l001_cuda_g.fn[kid], gx, 1U, 1U, bx, 1U, 1U, 0U, NULL, params, NULL) != 0)
        return L001_TENSOR_ERR_DEVICE_EXEC_FAILED;
    return l001_cuda_sync();
}
static int l001_cuda_launch2d(int kid, size_t nx, size_t ny, void **params) {
    if (!nx || !ny) return -1;
    unsigned bx = 16U, by = 16U;
    unsigned gx = (unsigned)((nx + bx - 1U) / bx);
    unsigned gy = (unsigned)((ny + by - 1U) / by);
    if (l001_cuda_g.cuLaunchKernel(l001_cuda_g.fn[kid], gx, gy, 1U, bx, by, 1U, 0U, NULL, params, NULL) != 0)
        return L001_TENSOR_ERR_DEVICE_EXEC_FAILED;
    return l001_cuda_sync();
}
static int l001_cuda_launch1(int kid, void **params) {
    if (l001_cuda_g.cuLaunchKernel(l001_cuda_g.fn[kid], 1U, 1U, 1U, 1U, 1U, 1U, 0U, NULL, params, NULL) != 0)
        return L001_TENSOR_ERR_DEVICE_EXEC_FAILED;
    return l001_cuda_sync();
}

static int l001_tensor_gpu_alloc3(size_t rows, size_t cols, uint8_t dtype, uint8_t requires_grad,
                                  uint8_t op, l001_tensor_node *lhs, l001_tensor_node *rhs,
                                  l001_tensor_node *aux, double scalar_arg, l001_tensor_node **out) {
    *out = NULL;
    if (!l001_cuda_init()) return L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
    if (rows == 0 || cols == 0 || rows > SIZE_MAX / cols) return L001_TENSOR_ERR_INVALID_SHAPE;
    size_t count = rows * cols;
    size_t elem_size = dtype == L001_TENSOR_DTYPE_F64 ? sizeof(double) : sizeof(float);
    if (count > SIZE_MAX / elem_size) return L001_TENSOR_ERR_INVALID_SHAPE;
    l001_tensor_node *node = (l001_tensor_node *)calloc(1, sizeof(l001_tensor_node));
    if (!node) return L001_TENSOR_ERR_OOM;
    node->refs = 1;
    node->dtype = dtype;
    node->requires_grad = requires_grad ? 1 : 0;
    node->op = op;
    node->device_kind = L001_TENSOR_DEV_GPU;
    node->rows = rows;
    node->cols = cols;
    node->count = count;
    node->scalar_arg = scalar_arg;
    int err = l001_cuda_alloc_bytes(count * elem_size, &node->device_data);
    if (err >= 0) { free(node); return err; }
    err = l001_cuda_zero_buffer(node->device_data, count * elem_size);
    if (err >= 0) { l001_cuda_free_buffer(node->device_data, count * elem_size); free(node); return err; }
    if (node->requires_grad) {
        if (lhs) { l001_tensor_retain(lhs); node->lhs = lhs; node->lhs_version = lhs->data_version; }
        if (rhs) { l001_tensor_retain(rhs); node->rhs = rhs; node->rhs_version = rhs->data_version; }
        if (aux) { l001_tensor_retain(aux); node->aux = aux; node->aux_version = aux->data_version; }
    }
    *out = node;
    return -1;
}

static int l001_tensor_gpu_ensure_grad(l001_tensor_node *node) {
    if (!node || !node->requires_grad) return -1;
    if (node->device_grad) return -1;
    size_t elem_size = node->dtype == L001_TENSOR_DTYPE_F64 ? sizeof(double) : sizeof(float);
    size_t bytes = node->count * elem_size;
    int err = l001_cuda_alloc_bytes(bytes, &node->device_grad);
    if (err >= 0) return err;
    err = l001_cuda_zero_buffer(node->device_grad, bytes);
    if (err >= 0) { l001_cuda_free_buffer(node->device_grad, bytes); node->device_grad = 0; return err; }
    return -1;
}
)C",
R"C(
static int l001_tensor_gpu_binary(l001_tensor_node *a, l001_tensor_node *b, uint8_t op, l001_tensor *out) {
    uint8_t req = (a->requires_grad || b->requires_grad) ? 1 : 0;
    int f32 = a->dtype == L001_TENSOR_DTYPE_F32;
    l001_tensor_node *node = NULL;
    int err = -1;
    if (op == L001_TOP_ADD || op == L001_TOP_SUB || op == L001_TOP_MUL) {
        if (a->rows != b->rows || a->cols != b->cols) return L001_TENSOR_ERR_SHAPE_MISMATCH;
        err = l001_tensor_gpu_alloc3(a->rows, a->cols, a->dtype, req, op, a, b, NULL, 0.0, &node);
        if (err >= 0) return err;
        uint32_t mode = op == L001_TOP_ADD ? 0U : (op == L001_TOP_SUB ? 1U : 2U);
        uint64_t pa = a->device_data, pb = b->device_data, po = node->device_data, n = node->count;
        void *ps[] = {&pa, &pb, &po, &n, &mode};
        err = l001_cuda_launch1d(f32 ? L001_CK_EWISE_F32 : L001_CK_EWISE_F64, node->count, ps);
    } else if (op == L001_TOP_MATMUL) {
        if (a->cols != b->rows) return L001_TENSOR_ERR_SHAPE_MISMATCH;
        err = l001_tensor_gpu_alloc3(a->rows, b->cols, a->dtype, req, op, a, b, NULL, 0.0, &node);
        if (err >= 0) return err;
        uint64_t M = a->rows, K = a->cols, N = b->cols, pa = a->device_data, pb = b->device_data, pc = node->device_data;
        void *ps[] = {&M, &K, &N, &pa, &pb, &pc};
        err = l001_cuda_launch2d(f32 ? L001_CK_MATMUL_F32 : L001_CK_MATMUL_F64, N, M, ps);
    } else if (op == L001_TOP_ADD_BIAS) {
        if (b->rows != 1 || b->cols != a->cols) return L001_TENSOR_ERR_SHAPE_MISMATCH;
        err = l001_tensor_gpu_alloc3(a->rows, a->cols, a->dtype, req, op, a, b, NULL, 0.0, &node);
        if (err >= 0) return err;
        uint64_t pa = a->device_data, pb = b->device_data, po = node->device_data, R = a->rows, C = a->cols;
        void *ps[] = {&pa, &pb, &po, &R, &C};
        err = l001_cuda_launch1d(f32 ? L001_CK_ADD_BIAS_F32 : L001_CK_ADD_BIAS_F64, node->count, ps);
    } else if (op == L001_TOP_MSE_LOSS) {
        if (a->rows != b->rows || a->cols != b->cols) return L001_TENSOR_ERR_SHAPE_MISMATCH;
        err = l001_tensor_gpu_alloc3(1, 1, a->dtype, req, op, a, b, NULL, 0.0, &node);
        if (err >= 0) return err;
        uint64_t pa = a->device_data, pb = b->device_data, po = node->device_data, n = a->count;
        uint32_t mode = 2U;
        void *ps[] = {&pa, &pb, &po, &n, &mode};
        err = l001_cuda_launch1(f32 ? L001_CK_REDUCE_F32 : L001_CK_REDUCE_F64, ps);
    } else if (op == L001_TOP_SOFTMAX_CE_LOSS) {
        if (a->rows != b->rows || a->cols != b->cols) return L001_TENSOR_ERR_SHAPE_MISMATCH;
        err = l001_tensor_gpu_alloc3(1, 1, a->dtype, req, op, a, b, NULL, 0.0, &node);
        if (err >= 0) return err;
        uint64_t pa = a->device_data, pb = b->device_data, po = node->device_data, R = a->rows, C = a->cols;
        void *ps[] = {&pa, &pb, &po, &R, &C};
        err = l001_cuda_launch1(f32 ? L001_CK_CE_F32 : L001_CK_CE_F64, ps);
    } else if (op == L001_TOP_CONCAT_COLS) {
        if (a->rows != b->rows) return L001_TENSOR_ERR_SHAPE_MISMATCH;
        if (a->cols > SIZE_MAX - b->cols) return L001_TENSOR_ERR_INVALID_SHAPE;
        err = l001_tensor_gpu_alloc3(a->rows, a->cols + b->cols, a->dtype, req, op, a, b, NULL, 0.0, &node);
        if (err >= 0) return err;
        uint64_t pa = a->device_data, pb = b->device_data, po = node->device_data, R = a->rows, C1 = a->cols, C2 = b->cols;
        void *ps[] = {&pa, &pb, &po, &R, &C1, &C2};
        err = l001_cuda_launch1d(f32 ? L001_CK_CONCAT_F32 : L001_CK_CONCAT_F64, node->count, ps);
    } else {
        return L001_TENSOR_ERR_INVALID_OP;
    }
    if (err >= 0) { l001_tensor_release(node); return err; }
    out->node = node;
    return -1;
}

static int l001_tensor_gpu_unary(l001_tensor_node *a, uint8_t op, double scalar_arg, l001_tensor *out) {
    int f32 = a->dtype == L001_TENSOR_DTYPE_F32;
    size_t rows = (op == L001_TOP_SUM || op == L001_TOP_MEAN) ? 1U : (op == L001_TOP_TRANSPOSE ? a->cols : a->rows);
    size_t cols = (op == L001_TOP_SUM || op == L001_TOP_MEAN) ? 1U : (op == L001_TOP_TRANSPOSE ? a->rows : a->cols);
    l001_tensor_node *node = NULL;
    int err = l001_tensor_gpu_alloc3(rows, cols, a->dtype, a->requires_grad, op, a, NULL, NULL, scalar_arg, &node);
    if (err >= 0) return err;
    uint64_t pa = a->device_data, po = node->device_data;
    if (op == L001_TOP_SCALE || op == L001_TOP_TANH || op == L001_TOP_RELU || op == L001_TOP_GELU) {
        uint64_t n = a->count;
        uint32_t mode = op == L001_TOP_SCALE ? 0U : (op == L001_TOP_TANH ? 1U : (op == L001_TOP_RELU ? 2U : 3U));
        double sc = scalar_arg;
        void *ps[] = {&pa, &po, &n, &mode, &sc};
        err = l001_cuda_launch1d(f32 ? L001_CK_UNARY_F32 : L001_CK_UNARY_F64, a->count, ps);
    } else if (op == L001_TOP_SUM || op == L001_TOP_MEAN) {
        uint64_t pb = 0, n = a->count;
        uint32_t mode = op == L001_TOP_SUM ? 0U : 1U;
        void *ps[] = {&pa, &pb, &po, &n, &mode};
        err = l001_cuda_launch1(f32 ? L001_CK_REDUCE_F32 : L001_CK_REDUCE_F64, ps);
    } else if (op == L001_TOP_TRANSPOSE) {
        uint64_t R = a->rows, C = a->cols;
        void *ps[] = {&pa, &po, &R, &C};
        err = l001_cuda_launch1d(f32 ? L001_CK_TRANSPOSE_F32 : L001_CK_TRANSPOSE_F64, a->count, ps);
    } else if (op == L001_TOP_SOFTMAX) {
        uint64_t R = a->rows, C = a->cols;
        void *ps[] = {&pa, &po, &R, &C};
        err = l001_cuda_launch1d(f32 ? L001_CK_SOFTMAX_F32 : L001_CK_SOFTMAX_F64, a->rows, ps);
    } else {
        err = L001_TENSOR_ERR_INVALID_OP;
    }
    if (err >= 0) { l001_tensor_release(node); return err; }
    out->node = node;
    return -1;
}

static int l001_tensor_gpu_layer_norm(l001_tensor_node *x, l001_tensor_node *g, l001_tensor_node *b,
                                      double eps, l001_tensor *out) {
    uint8_t req = (x->requires_grad || g->requires_grad || b->requires_grad) ? 1 : 0;
    l001_tensor_node *node = NULL;
    int err = l001_tensor_gpu_alloc3(x->rows, x->cols, x->dtype, req, L001_TOP_LAYER_NORM, x, g, b, eps, &node);
    if (err >= 0) return err;
    uint64_t px = x->device_data, pg = g->device_data, pb = b->device_data, po = node->device_data, R = x->rows, C = x->cols;
    void *ps[] = {&px, &pg, &pb, &po, &R, &C, &eps};
    err = l001_cuda_launch1d(x->dtype == L001_TENSOR_DTYPE_F32 ? L001_CK_LN_F32 : L001_CK_LN_F64, x->rows, ps);
    if (err >= 0) { l001_tensor_release(node); return err; }
    out->node = node;
    return -1;
}

static int l001_tensor_gpu_embedding(l001_tensor_node *table, const size_t *ids, size_t len, l001_tensor *out) {
    l001_tensor_node *node = NULL;
    int err = l001_tensor_gpu_alloc3(len, table->cols, table->dtype, table->requires_grad,
                                     L001_TOP_EMBEDDING, table, NULL, NULL, 0.0, &node);
    if (err >= 0) return err;
    uint64_t d_ids = 0;
    size_t id_bytes = len * sizeof(size_t);
    err = l001_cuda_alloc_bytes(id_bytes, &d_ids);
    if (err >= 0) { l001_tensor_release(node); return err; }
    err = l001_cuda_copy_h2d(d_ids, ids, id_bytes);
    if (err >= 0) { l001_cuda_free_buffer(d_ids, id_bytes); l001_tensor_release(node); return err; }
    uint64_t pt = table->device_data, po = node->device_data, L = len, D = table->cols;
    void *ps[] = {&pt, &d_ids, &po, &L, &D};
    err = l001_cuda_launch1d(table->dtype == L001_TENSOR_DTYPE_F32 ? L001_CK_EMBED_F32 : L001_CK_EMBED_F64, node->count, ps);
    if (err >= 0) { l001_cuda_free_buffer(d_ids, id_bytes); l001_tensor_release(node); return err; }
    if (node->requires_grad) node->device_indices = d_ids;
    else l001_cuda_free_buffer(d_ids, id_bytes);
    out->node = node;
    return -1;
}

static int l001_tensor_gpu_reshape(l001_tensor_node *a, size_t rows, size_t cols, l001_tensor *out) {
    l001_tensor_node *node = NULL;
    int err = l001_tensor_gpu_alloc3(rows, cols, a->dtype, a->requires_grad, L001_TOP_RESHAPE, a, NULL, NULL, 0.0, &node);
    if (err >= 0) return err;
    size_t elem = a->dtype == L001_TENSOR_DTYPE_F64 ? sizeof(double) : sizeof(float);
    err = l001_cuda_copy_d2d(node->device_data, a->device_data, a->count * elem);
    if (err >= 0) { l001_tensor_release(node); return err; }
    out->node = node;
    return -1;
}

static int l001_tensor_gpu_slice_cols(l001_tensor_node *a, size_t start_col, size_t width, l001_tensor *out) {
    l001_tensor_node *node = NULL;
    int err = l001_tensor_gpu_alloc3(a->rows, width, a->dtype, a->requires_grad, L001_TOP_SLICE_COLS, a, NULL, NULL, 0.0, &node);
    if (err >= 0) return err;
    node->slice_start = start_col;
    uint64_t pa = a->device_data, po = node->device_data, R = a->rows, SC = a->cols, S = start_col, W = width;
    void *ps[] = {&pa, &po, &R, &SC, &S, &W};
    err = l001_cuda_launch1d(a->dtype == L001_TENSOR_DTYPE_F32 ? L001_CK_SLICE_F32 : L001_CK_SLICE_F64, node->count, ps);
    if (err >= 0) { l001_tensor_release(node); return err; }
    out->node = node;
    return -1;
}
)C",
R"C(
static int l001_tensor_gpu_backward_node(l001_tensor_node *n) {
    l001_tensor_node *a = n->lhs, *b = n->rhs, *aux = n->aux;
    if (n->op == L001_TOP_LEAF) return -1;
    int f32 = n->dtype == L001_TENSOR_DTYPE_F32;
    uint64_t dout = n->device_grad;
    if (n->op == L001_TOP_ADD || n->op == L001_TOP_SUB || n->op == L001_TOP_SCALE || n->op == L001_TOP_RESHAPE) {
        double al_a = (n->op == L001_TOP_SCALE) ? n->scalar_arg : 1.0;
        double al_b = (n->op == L001_TOP_SUB) ? -1.0 : 1.0;
        uint64_t cnt = n->count;
        if (a && a->requires_grad) {
            uint64_t da = a->device_grad;
            void *ps[] = {&da, &dout, &cnt, &al_a};
            int e = l001_cuda_launch1d(f32 ? L001_CK_AXPY_F32 : L001_CK_AXPY_F64, n->count, ps);
            if (e >= 0) return e;
        }
        if (b && b->requires_grad && (n->op == L001_TOP_ADD || n->op == L001_TOP_SUB)) {
            uint64_t db = b->device_grad;
            void *ps[] = {&db, &dout, &cnt, &al_b};
            return l001_cuda_launch1d(f32 ? L001_CK_AXPY_F32 : L001_CK_AXPY_F64, n->count, ps);
        }
        return -1;
    } else if (n->op == L001_TOP_MUL) {
        uint64_t cnt = n->count;
        if (a && a->requires_grad) {
            uint64_t ot = b->device_data, da = a->device_grad;
            void *ps[] = {&dout, &ot, &da, &cnt};
            int e = l001_cuda_launch1d(f32 ? L001_CK_MUL_BWD_F32 : L001_CK_MUL_BWD_F64, n->count, ps);
            if (e >= 0) return e;
        }
        if (b && b->requires_grad) {
            uint64_t ot = a->device_data, db = b->device_grad;
            void *ps[] = {&dout, &ot, &db, &cnt};
            return l001_cuda_launch1d(f32 ? L001_CK_MUL_BWD_F32 : L001_CK_MUL_BWD_F64, n->count, ps);
        }
        return -1;
    } else if (n->op == L001_TOP_MATMUL) {
        uint64_t M = a->rows, K = a->cols, N = b->cols;
        if (a && a->requires_grad) {
            uint64_t pb = b->device_data, da = a->device_grad;
            void *ps[] = {&M, &K, &N, &dout, &pb, &da};
            int e = l001_cuda_launch2d(f32 ? L001_CK_MATMUL_GA_F32 : L001_CK_MATMUL_GA_F64, K, M, ps);
            if (e >= 0) return e;
        }
        if (b && b->requires_grad) {
            uint64_t pa = a->device_data, db = b->device_grad;
            void *ps[] = {&M, &K, &N, &pa, &dout, &db};
            return l001_cuda_launch2d(f32 ? L001_CK_MATMUL_GB_F32 : L001_CK_MATMUL_GB_F64, N, K, ps);
        }
        return -1;
    } else if (n->op == L001_TOP_ADD_BIAS) {
        if (a && a->requires_grad) {
            uint64_t da = a->device_grad, cnt = n->count; double one = 1.0;
            void *ps[] = {&da, &dout, &cnt, &one};
            int e = l001_cuda_launch1d(f32 ? L001_CK_AXPY_F32 : L001_CK_AXPY_F64, n->count, ps);
            if (e >= 0) return e;
        }
        if (b && b->requires_grad) {
            uint64_t db = b->device_grad, R = n->rows, C = n->cols;
            void *ps[] = {&dout, &db, &R, &C};
            return l001_cuda_launch1d(f32 ? L001_CK_ADD_BIAS_BWD_F32 : L001_CK_ADD_BIAS_BWD_F64, n->cols, ps);
        }
        return -1;
    } else if (n->op == L001_TOP_TANH || n->op == L001_TOP_RELU || n->op == L001_TOP_GELU) {
        if (!a || !a->requires_grad) return -1;
        uint64_t pa = a->device_data, py = n->device_data, da = a->device_grad, cnt = n->count;
        uint32_t mode = n->op == L001_TOP_TANH ? 1U : (n->op == L001_TOP_RELU ? 2U : 3U);
        void *ps[] = {&pa, &py, &dout, &da, &cnt, &mode};
        return l001_cuda_launch1d(f32 ? L001_CK_UNARY_BWD_F32 : L001_CK_UNARY_BWD_F64, n->count, ps);
    } else if (n->op == L001_TOP_SUM || n->op == L001_TOP_MEAN) {
        if (!a || !a->requires_grad) return -1;
        uint64_t da = a->device_grad, cnt = a->count;
        double sc = n->op == L001_TOP_MEAN ? (1.0 / (double)a->count) : 1.0;
        void *ps[] = {&da, &dout, &cnt, &sc};
        return l001_cuda_launch1d(f32 ? L001_CK_BCAST_ADD_F32 : L001_CK_BCAST_ADD_F64, a->count, ps);
    } else if (n->op == L001_TOP_MSE_LOSS) {
        uint64_t pa = a->device_data, pb = b->device_data, da = a->requires_grad ? a->device_grad : 0,
                 db = b->requires_grad ? b->device_grad : 0, cnt = a->count;
        uint32_t fa = a->requires_grad ? 1U : 0U, fb = b->requires_grad ? 1U : 0U;
        void *ps[] = {&pa, &pb, &dout, &da, &db, &cnt, &fa, &fb};
        return l001_cuda_launch1d(f32 ? L001_CK_MSE_BWD_F32 : L001_CK_MSE_BWD_F64, a->count, ps);
    } else if (n->op == L001_TOP_SOFTMAX_CE_LOSS) {
        uint64_t pa = a->device_data, pb = b->device_data, da = a->requires_grad ? a->device_grad : 0,
                 db = b->requires_grad ? b->device_grad : 0, R = a->rows, C = a->cols;
        uint32_t fa = a->requires_grad ? 1U : 0U, fb = b->requires_grad ? 1U : 0U;
        void *ps[] = {&pa, &pb, &dout, &da, &db, &R, &C, &fa, &fb};
        return l001_cuda_launch1d(f32 ? L001_CK_CE_BWD_F32 : L001_CK_CE_BWD_F64, a->rows, ps);
    } else if (n->op == L001_TOP_TRANSPOSE) {
        if (!a || !a->requires_grad) return -1;
        uint64_t da = a->device_grad, R = a->rows, C = a->cols;
        void *ps[] = {&dout, &da, &R, &C};
        return l001_cuda_launch1d(f32 ? L001_CK_TRANSPOSE_BWD_F32 : L001_CK_TRANSPOSE_BWD_F64, a->count, ps);
    } else if (n->op == L001_TOP_SOFTMAX) {
        if (!a || !a->requires_grad) return -1;
        uint64_t py = n->device_data, da = a->device_grad, R = n->rows, C = n->cols;
        void *ps[] = {&py, &dout, &da, &R, &C};
        return l001_cuda_launch1d(f32 ? L001_CK_SOFTMAX_BWD_F32 : L001_CK_SOFTMAX_BWD_F64, n->rows, ps);
    } else if (n->op == L001_TOP_LAYER_NORM) {
        uint64_t px = a->device_data, pg = b->device_data,
                 dx = (a && a->requires_grad) ? a->device_grad : 0,
                 dg = (b && b->requires_grad) ? b->device_grad : 0,
                 db = (aux && aux->requires_grad) ? aux->device_grad : 0,
                 R = a->rows, C = a->cols;
        double eps = n->scalar_arg;
        uint32_t fx = (a && a->requires_grad) ? 1U : 0U, fg = (b && b->requires_grad) ? 1U : 0U,
                 fb = (aux && aux->requires_grad) ? 1U : 0U;
        void *ps[] = {&px, &pg, &dout, &dx, &dg, &db, &R, &C, &eps, &fx, &fg, &fb};
        return l001_cuda_launch1(f32 ? L001_CK_LN_BWD_F32 : L001_CK_LN_BWD_F64, ps);
    } else if (n->op == L001_TOP_EMBEDDING) {
        if (!a || !a->requires_grad || !n->device_indices) return -1;
        uint64_t pids = n->device_indices, dt = a->device_grad, L = n->rows, D = n->cols;
        void *ps[] = {&pids, &dout, &dt, &L, &D};
        return l001_cuda_launch1d(f32 ? L001_CK_EMBED_BWD_F32 : L001_CK_EMBED_BWD_F64, n->cols, ps);
    } else if (n->op == L001_TOP_SLICE_COLS) {
        if (!a || !a->requires_grad) return -1;
        uint64_t da = a->device_grad, R = a->rows, SC = a->cols, S = n->slice_start, W = n->cols;
        void *ps[] = {&dout, &da, &R, &SC, &S, &W};
        return l001_cuda_launch1d(f32 ? L001_CK_SLICE_BWD_F32 : L001_CK_SLICE_BWD_F64, n->count, ps);
    } else if (n->op == L001_TOP_CONCAT_COLS) {
        uint64_t da = (a && a->requires_grad) ? a->device_grad : 0,
                 db = (b && b->requires_grad) ? b->device_grad : 0,
                 R = n->rows, C1 = a->cols, C2 = b->cols;
        uint32_t fa = (a && a->requires_grad) ? 1U : 0U, fb = (b && b->requires_grad) ? 1U : 0U;
        void *ps[] = {&dout, &da, &db, &R, &C1, &C2, &fa, &fb};
        return l001_cuda_launch1d(f32 ? L001_CK_CONCAT_BWD_F32 : L001_CK_CONCAT_BWD_F64, n->count, ps);
    }
    return L001_TENSOR_ERR_INVALID_OP;
}

static int l001_tensor_gpu_seed_root_grad(l001_tensor_node *root) {
    if (root->dtype == L001_TENSOR_DTYPE_F64) {
        double cur = 0.0;
        int e = l001_cuda_copy_d2h(&cur, root->device_grad, sizeof(double));
        if (e >= 0) return e;
        cur += 1.0;
        return l001_cuda_copy_h2d(root->device_grad, &cur, sizeof(double));
    } else {
        float cur = 0.0f;
        int e = l001_cuda_copy_d2h(&cur, root->device_grad, sizeof(float));
        if (e >= 0) return e;
        cur += 1.0f;
        return l001_cuda_copy_h2d(root->device_grad, &cur, sizeof(float));
    }
}

static int l001_tensor_gpu_sgd_step(l001_tensor_node *n, double lr) {
    if (!n->device_grad) return -1;
    uint64_t p = n->device_data, g = n->device_grad, cnt = n->count;
    double neg_lr = -lr;
    void *ps[] = {&p, &g, &cnt, &neg_lr};
    return l001_cuda_launch1d(n->dtype == L001_TENSOR_DTYPE_F32 ? L001_CK_AXPY_F32 : L001_CK_AXPY_F64, n->count, ps);
}

static int l001_tensor_gpu_adamw_step(l001_tensor_node *p, l001_tensor_node *mn, l001_tensor_node *vn,
                                      double lr, double b1, double b2, double bc1, double bc2,
                                      double eps, double decay) {
    uint64_t pp = p->device_data, pg = p->device_grad, pm = mn->device_data, pv = vn->device_data, cnt = p->count;
    uint32_t has_g = p->device_grad ? 1U : 0U;
    void *ps[] = {&pp, &pg, &pm, &pv, &cnt, &has_g, &lr, &b1, &b2, &bc1, &bc2, &eps, &decay};
    return l001_cuda_launch1d(p->dtype == L001_TENSOR_DTYPE_F32 ? L001_CK_ADAMW_F32 : L001_CK_ADAMW_F64, p->count, ps);
}

static int l001_tensor_gpu_grad_norm(l001_tensor_node *n, double *out) {
    *out = 0.0;
    if (!n->device_grad) return -1;
    uint64_t d_out = 0;
    int err = l001_cuda_alloc_bytes(sizeof(double), &d_out);
    if (err >= 0) return err;
    uint64_t pg = n->device_grad, cnt = n->count;
    void *ps[] = {&pg, &d_out, &cnt};
    err = l001_cuda_launch1(n->dtype == L001_TENSOR_DTYPE_F32 ? L001_CK_GNORM_F32 : L001_CK_GNORM_F64, ps);
    if (err < 0) err = l001_cuda_copy_d2h(out, d_out, sizeof(double));
    l001_cuda_free_buffer(d_out, sizeof(double));
    return err;
}

static int l001_tensor_gpu_scale_grad(l001_tensor_node *n, double ratio) {
    if (!n->device_grad) return -1;
    uint64_t pg = n->device_grad, cnt = n->count;
    void *ps[] = {&pg, &cnt, &ratio};
    return l001_cuda_launch1d(n->dtype == L001_TENSOR_DTYPE_F32 ? L001_CK_SCALE_IP_F32 : L001_CK_SCALE_IP_F64, n->count, ps);
}
)C",
R"C(
static uint8_t l001_tensor_gpu_available(void) { return l001_cuda_init() ? 1 : 0; }

static int l001_tensor_to_gpu(const l001_tensor *src_in, l001_tensor *out) {
    out->node = NULL;
    if (!src_in || !src_in->node) return L001_TENSOR_ERR_INVALID_OP;
    if (!l001_cuda_init()) return L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
    l001_tensor_node *s = src_in->node;
    l001_tensor_node *node = NULL;
    int err = l001_tensor_gpu_alloc3(s->rows, s->cols, s->dtype, s->requires_grad,
                                     L001_TOP_LEAF, NULL, NULL, NULL, 0.0, &node);
    if (err >= 0) return err;
    size_t elem = s->dtype == L001_TENSOR_DTYPE_F64 ? sizeof(double) : sizeof(float);
    size_t bytes = s->count * elem;
    if (s->device_kind == L001_TENSOR_DEV_GPU)
        err = l001_cuda_copy_d2d(node->device_data, s->device_data, bytes);
    else
        err = l001_cuda_copy_h2d(node->device_data,
                                 s->dtype == L001_TENSOR_DTYPE_F64 ? (const void *)s->data_f64 : (const void *)s->data_f32,
                                 bytes);
    if (err >= 0) { l001_tensor_release(node); return err; }
    if (s->device_kind == L001_TENSOR_DEV_GPU && s->device_grad) {
        err = l001_tensor_gpu_ensure_grad(node);
        if (err < 0) err = l001_cuda_copy_d2d(node->device_grad, s->device_grad, bytes);
    } else if (s->device_kind == L001_TENSOR_DEV_CPU && (s->grad_f64 || s->grad_f32)) {
        err = l001_tensor_gpu_ensure_grad(node);
        if (err < 0) err = l001_cuda_copy_h2d(node->device_grad,
                                              s->dtype == L001_TENSOR_DTYPE_F64 ? (const void *)s->grad_f64 : (const void *)s->grad_f32,
                                              bytes);
    }
    if (err >= 0) { l001_tensor_release(node); return err; }
    out->node = node;
    return -1;
}

static int l001_tensor_to_cpu(const l001_tensor *src_in, l001_tensor *out) {
    out->node = NULL;
    if (!src_in || !src_in->node) return L001_TENSOR_ERR_INVALID_OP;
    l001_tensor_node *s = src_in->node;
    l001_tensor_node *node = NULL;
    int err = l001_tensor_alloc(s->rows, s->cols, s->dtype, s->requires_grad,
                                L001_TOP_LEAF, NULL, NULL, 0.0, &node);
    if (err >= 0) return err;
    size_t elem = s->dtype == L001_TENSOR_DTYPE_F64 ? sizeof(double) : sizeof(float);
    size_t bytes = s->count * elem;
    void *dst_data = s->dtype == L001_TENSOR_DTYPE_F64 ? (void *)node->data_f64 : (void *)node->data_f32;
    if (s->device_kind == L001_TENSOR_DEV_GPU) {
        err = l001_cuda_copy_d2h(dst_data, s->device_data, bytes);
        if (err >= 0) { l001_tensor_release(node); return err; }
        if (s->device_grad) {
            err = l001_tensor_ensure_grad(node);
            if (err >= 0) { l001_tensor_release(node); return err; }
            void *dst_grad = s->dtype == L001_TENSOR_DTYPE_F64 ? (void *)node->grad_f64 : (void *)node->grad_f32;
            err = l001_cuda_copy_d2h(dst_grad, s->device_grad, bytes);
            if (err >= 0) { l001_tensor_release(node); return err; }
        }
    } else {
        const void *src_data = s->dtype == L001_TENSOR_DTYPE_F64 ? (const void *)s->data_f64 : (const void *)s->data_f32;
        memcpy(dst_data, src_data, bytes);
        if (s->grad_f64 || s->grad_f32) {
            err = l001_tensor_ensure_grad(node);
            if (err >= 0) { l001_tensor_release(node); return err; }
            void *dst_grad = s->dtype == L001_TENSOR_DTYPE_F64 ? (void *)node->grad_f64 : (void *)node->grad_f32;
            const void *src_grad = s->dtype == L001_TENSOR_DTYPE_F64 ? (const void *)s->grad_f64 : (const void *)s->grad_f32;
            memcpy(dst_grad, src_grad, bytes);
        }
    }
    out->node = node;
    return -1;
}
#else
static uint8_t l001_tensor_gpu_available(void) { return 0; }
static int l001_tensor_to_gpu(const l001_tensor *src_in, l001_tensor *out) {
    out->node = NULL;
    if (!src_in || !src_in->node) return L001_TENSOR_ERR_INVALID_OP;
    return L001_TENSOR_ERR_DEVICE_UNAVAILABLE;
}
static int l001_tensor_to_cpu(const l001_tensor *src_in, l001_tensor *out) {
    out->node = NULL;
    if (!src_in || !src_in->node) return L001_TENSOR_ERR_INVALID_OP;
    l001_tensor_node *s = src_in->node;
    l001_tensor_node *node = NULL;
    int err = l001_tensor_alloc(s->rows, s->cols, s->dtype, s->requires_grad,
                                L001_TOP_LEAF, NULL, NULL, 0.0, &node);
    if (err >= 0) return err;
    size_t elem = s->dtype == L001_TENSOR_DTYPE_F64 ? sizeof(double) : sizeof(float);
    size_t bytes = s->count * elem;
    void *dst_data = s->dtype == L001_TENSOR_DTYPE_F64 ? (void *)node->data_f64 : (void *)node->data_f32;
    const void *src_data = s->dtype == L001_TENSOR_DTYPE_F64 ? (const void *)s->data_f64 : (const void *)s->data_f32;
    memcpy(dst_data, src_data, bytes);
    if (s->grad_f64 || s->grad_f32) {
        err = l001_tensor_ensure_grad(node);
        if (err >= 0) { l001_tensor_release(node); return err; }
        void *dst_grad = s->dtype == L001_TENSOR_DTYPE_F64 ? (void *)node->grad_f64 : (void *)node->grad_f32;
        const void *src_grad = s->dtype == L001_TENSOR_DTYPE_F64 ? (const void *)s->grad_f64 : (const void *)s->grad_f32;
        memcpy(dst_grad, src_grad, bytes);
    }
    out->node = node;
    return -1;
}
#endif
)C"
});

} // namespace l001
