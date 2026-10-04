#define main l001_generated_main
#include "generated.c"
#undef main

#ifndef L001_ARRAY_TYPE
#error "L001_ARRAY_TYPE must name the generated Array<Packet> type"
#endif

_Static_assert(sizeof(l001_record_Packet) == 24 && _Alignof(l001_record_Packet) == 8,
               "Packet target layout");
_Static_assert(offsetof(l001_record_Packet, l001_field_lead) == 0 &&
               offsetof(l001_record_Packet, l001_field_count) == 8 &&
               offsetof(l001_record_Packet, l001_field_flag) == 16,
               "Packet target field offsets");
_Static_assert(sizeof(l001_enum_Choice) == 24 && _Alignof(l001_enum_Choice) == 8 &&
               offsetof(l001_enum_Choice, l001_tag) == 0 &&
               offsetof(l001_enum_Choice, l001_payload) == 8,
               "Choice target layout");
_Static_assert(offsetof(l001_enum_Choice, l001_payload.l001_variant_Large.l001_slot_0) == 8 &&
               offsetof(l001_enum_Choice, l001_payload.l001_variant_Large.l001_slot_1) == 16,
               "Choice target payload offsets");
_Static_assert(sizeof(l001_record_Nested) == 56 && _Alignof(l001_record_Nested) == 8 &&
               offsetof(l001_record_Nested, l001_field_packet) == 0 &&
               offsetof(l001_record_Nested, l001_field_choice) == 24 &&
               offsetof(l001_record_Nested, l001_field_tail) == 48,
               "Nested target layout");
_Static_assert(sizeof(L001_ARRAY_TYPE) == 24 && _Alignof(L001_ARRAY_TYPE) == 8 &&
               offsetof(L001_ARRAY_TYPE, data) == 0 &&
               offsetof(L001_ARRAY_TYPE, length) == 8 &&
               offsetof(L001_ARRAY_TYPE, capacity) == 16,
               "Array target layout");

int main(int argc, char **argv) {
    (void)argv;
    l001_enum_Choice value;
    memset(&value, 0xa5, sizeof(value));
    value.l001_tag = argc == 1 ? 2U : 99U;
    return l001_fn_score(value);
}
