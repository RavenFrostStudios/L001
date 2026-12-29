/* L001 - Created by RavenFrostStudios. */
#include "single_lib.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
    int id;
    int ok;
} WorkerArg;

static void *worker(void *raw) {
    WorkerArg *arg = (WorkerArg *)raw;
    arg->ok = 1;
    for (int i = 0; i < 64; ++i) {
        int64_t s = l001_demo_add((int64_t)arg->id * 100 + i, 42);
        if (s != (int64_t)arg->id * 100 + i + 42) { arg->ok = 0; return NULL; }
        double xs[3] = { (double)(arg->id + 1), (double)(i % 5), 2.0 };
        double ws[3] = { 1.5, -0.5, 3.0 };
        l001_slice_const_f64 sx = { xs, 3 };
        l001_slice_const_f64 sw = { ws, 3 };
        double got = l001_demo_tensor_dot(sx, sw);
        double want = xs[0] * ws[0] + xs[1] * ws[1] + xs[2] * ws[2];
        if (fabs(got - want) > 1e-12) { arg->ok = 0; return NULL; }
    }
    return NULL;
}

int main(void) {
    if (l001_demo_add(19, 23) != 42) return 1;
    l001_demo_noop(7);
    Vec2 v = l001_demo_vec_add((Vec2){1.5, -2.0}, (Vec2){2.5, 5.5});
    if (fabs(v.x - 4.0) > 1e-12 || fabs(v.y - 3.5) > 1e-12) return 2;

    static const uint8_t ok_utf8[] = "caf\xc3\xa9";
    static const uint8_t bad_utf8[] = { 0xff, 0xfe };
    if (l001_demo_utf8_len((l001_slice_const_u8){ ok_utf8, sizeof(ok_utf8) - 1 }) != 5) return 3;
    if (l001_demo_utf8_len((l001_slice_const_u8){ bad_utf8, sizeof(bad_utf8) }) != -1) return 4;
    if (l001_demo_utf8_len((l001_slice_const_u8){ NULL, 0 }) != 0) return 5;

    double xs[3] = { 1.0, 2.0, 3.0 };
    double ws[3] = { 4.0, 5.0, 6.0 };
    double dot = l001_demo_tensor_dot((l001_slice_const_f64){ xs, 3 }, (l001_slice_const_f64){ ws, 3 });
    if (fabs(dot - 32.0) > 1e-12) return 6;

    pthread_t threads[4];
    WorkerArg args[4];
    for (int t = 0; t < 4; ++t) {
        args[t].id = t + 1;
        args[t].ok = 0;
        if (pthread_create(&threads[t], NULL, worker, &args[t]) != 0) return 7;
    }
    for (int t = 0; t < 4; ++t) {
        pthread_join(threads[t], NULL);
        if (!args[t].ok) return 8;
    }
    return 0;
}
