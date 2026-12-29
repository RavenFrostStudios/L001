/* L001 - Created by RavenFrostStudios. */
#include "multi_lib.h"

int main(void) {
    math_Pair p = l001_multi_make_pair(30, 12);
    if (p.lo != 12 || p.hi != 30) return 1;
    if (l001_multi_pair_sum(p) != 42) return 2;
    if (l001_multi_scaled_sum(9, 5, 3) != 42) return 3;
    return 0;
}
