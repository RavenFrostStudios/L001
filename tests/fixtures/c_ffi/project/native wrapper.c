#include "l001_modules.h"
#include "ffi_config.h"
#include <math.h>

int64_t l001_native_twice(int64_t value) {
    return (int64_t)fmod((double)value * L001_FFI_MULTIPLIER, 100.0);
}

l001_record_l001m_6d61696e_50616972 l001_native_swap(
    l001_record_l001m_6d61696e_50616972 value) {
    l001_record_l001m_6d61696e_50616972 result =
        {value.l001_field_right, value.l001_field_left};
    return result;
}

void l001_native_touch(void) {}
