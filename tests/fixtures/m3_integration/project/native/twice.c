#include "l001_modules.h"
#include "twice_config.h"
#include <math.h>

int64_t l001_integration_twice(int64_t value) {
    return (int64_t)fmod((double)value * L001_TWICE_FACTOR, 100.0);
}
