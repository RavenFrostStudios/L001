// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define main l001_source_main
#include "generated.c"
#undef main

static int cases = 0;
static void require(int condition, const char* name) {
    if (!condition) {
        fprintf(stderr, "floating check failed: %s\n", name);
        exit(1);
    }
    ++cases;
}

int main(void) {
    double nan = l001_fn_nan64();
    double inf = l001_fn_inf64();
    double negative_zero = l001_fn_negative_zero();
    require(l001_fn_add32(1.25f, 2.5f) == 3.75f, "F32 addition");
    require(l001_fn_literal_left32(2.5f) == 3.5f, "F32 expected literal on left");
    require(l001_fn_literal_compare32(1.0f), "F32 comparison literal inference");
    require(l001_fn_sub32(7.0f, 2.5f) == 4.5f, "F32 subtraction");
    require(l001_fn_mul32(-3.0f, 2.0f) == -6.0f, "F32 multiplication");
    require(l001_fn_div32(7.0f, 2.0f) == 3.5f, "F32 division");
    require(l001_fn_add64(1.25, 2.5) == 3.75, "F64 addition");
    require(l001_fn_sub64(7.0, 2.5) == 4.5, "F64 subtraction");
    require(l001_fn_mul64(-3.0, 2.0) == -6.0, "F64 multiplication");
    require(l001_fn_div64(7.0, 2.0) == 3.5, "F64 division");
    require(l001_fn_neg32(2.5f) == -2.5f, "F32 negation");
    require(l001_fn_neg64(2.5) == -2.5, "F64 negation");
    require(l001_fn_literal32() == 0.1f, "expected F32 literal");
    require(l001_fn_literal64() == 100.0, "F64 exponent literal");
    require(isnan(nan), "zero divided by zero is NaN");
    require(isinf(inf) && !signbit(inf), "positive infinity");
    require(isinf(l001_fn_div32(1.0f, 0.0f)) && !signbit(l001_fn_div32(1.0f, 0.0f)),
            "F32 division by zero");
    require(isinf(l001_fn_div64(-1.0, 0.0)) && signbit(l001_fn_div64(-1.0, 0.0)),
            "negative infinity");
    require(negative_zero == 0.0 && signbit(negative_zero), "negative zero sign");
    require(isinf(l001_fn_div64(1.0, negative_zero)) &&
            signbit(l001_fn_div64(1.0, negative_zero)), "division by negative zero");
    require(!l001_fn_eq64(nan, nan), "NaN equality");
    require(l001_fn_ne64(nan, nan), "NaN inequality");
    require(!l001_fn_lt64(nan, 1.0), "NaN less than");
    require(!l001_fn_le64(nan, 1.0), "NaN less or equal");
    require(!l001_fn_gt64(nan, 1.0), "NaN greater than");
    require(!l001_fn_ge64(nan, 1.0), "NaN greater or equal");
    require(l001_fn_eq64(negative_zero, 0.0), "signed zero equality");
    require(!l001_fn_lt64(negative_zero, 0.0), "signed zero ordering");
    require(l001_fn_lt64(-2.0, 1.0), "ordinary less than");
    require(l001_fn_le64(1.0, 1.0), "ordinary less or equal");
    require(l001_fn_gt64(2.0, 1.0), "ordinary greater than");
    require(l001_fn_ge64(1.0, 1.0), "ordinary greater or equal");
    require(l001_fn_ne64(1.0, 2.0), "ordinary inequality");
    require(l001_fn_eq32(1.5f, 1.5f), "F32 equality");
    float zero32 = 0.0f;
    float nan32 = l001_fn_div32(zero32, zero32);
    require(!l001_fn_eq32(nan32, nan32), "F32 NaN equality");
    require(l001_fn_ne32(nan32, nan32), "F32 NaN inequality");
    require(signbit(l001_fn_neg32(0.0f)), "F32 negative zero sign");
    require(l001_fn_gt64(inf, 1e308), "infinity ordering");
    require(l001_fn_regroup(1e308, -1e308, 1.0) == 1.0,
            "no implicit reassociation");
    require(l001_fn_contract(1.0 + 0x1p-27, 1.0 - 0x1p-27, -1.0) == 0.0,
            "no implicit FMA contraction");
    printf("FLOAT_CASES=%d\n", cases);
    return 0;
}
