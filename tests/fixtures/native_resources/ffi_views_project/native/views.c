/* L001 - Created by RavenFrostStudios. */
/* Copyright (c) 2026 RavenFrostStudios. */
#include "l001_modules.h"

double l001_test_dot_f64(l001_slice_const_f64 a, l001_slice_const_f64 b) {
    size_t n = a.length < b.length ? a.length : b.length;
    double sum = 0.0;
    for (size_t i = 0; i < n; ++i) sum += a.data[i] * b.data[i];
    return sum;
}

void l001_test_axpy_f64(double alpha, l001_slice_const_f64 x, l001_slice_mut_f64 y) {
    size_t n = x.length < y.length ? x.length : y.length;
    for (size_t i = 0; i < n; ++i) y.data[i] += alpha * x.data[i];
}

uint64_t l001_test_sum_u8(l001_slice_const_u8 bytes) {
    uint64_t total = 0;
    for (size_t i = 0; i < bytes.length; ++i) total += (uint64_t)bytes.data[i];
    return total;
}

void l001_test_negate_i32(l001_slice_mut_i32 values) {
    for (size_t i = 0; i < values.length; ++i) values.data[i] = -values.data[i];
}
