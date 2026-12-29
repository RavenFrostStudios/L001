// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "mir_internal.hpp"
#include "tensor_runtime.hpp"
#include "tensor_gpu_runtime.hpp"
#include "json_runtime.hpp"
#include "io_mock_runtime.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace l001 {
namespace {
using namespace mir_detail;

std::string c_type(TypeId type, const MirProgram& program) {
    for (const auto& borrow : program.borrow_types)
        if (borrow.type == type)
            return c_type(borrow.base, program) + " *";
    auto scalar = scalar_from_id(type);
    if (scalar) return std::string(scalar_c_type(*scalar));
    if (type == text_type()) return "l001_text";
    if (const auto* h = find_builtin_handle(type)) return std::string(h->c_type);
    for (const auto& array : program.arrays)
        if (array.type == type) return "l001_array_" + std::to_string(type.value);
    for (const auto& map : program.maps)
        if (map.type == type) return "l001_map_" + std::to_string(type.value);
    for (const auto& record : program.records)
        if (record.type == type) return "l001_record_" + record.name;
    for (const auto& enumeration : program.enums)
        if (enumeration.type == type)
            return enumeration.builtin ? "l001_enum_inst_" + std::to_string(type.value) :
                                         "l001_enum_" + enumeration.name;
    throw std::logic_error("C emitter received unsupported MIR type");
}


std::string value_name(ValueId value) { return "l001_v_" + std::to_string(value.value); }
std::string block_name(BlockId block) { return "l001_block_" + std::to_string(block.value); }
std::string function_name(std::string_view name) { return "l001_fn_" + std::string(name); }
std::string parameter_name(std::string_view name) { return "l001_param_" + std::string(name); }
std::string field_name(std::string_view name) { return "l001_field_" + std::string(name); }
std::string live_name(SymbolId symbol) { return "l001_live_" + std::to_string(symbol.value); }
std::string drop_name(TypeId type) { return "l001_drop_" + std::to_string(type.value); }
std::string clone_name(TypeId type) { return "l001_clone_" + std::to_string(type.value); }

std::string constant_c(const MirOperation& op) {
    ScalarType type = *scalar_from_id(op.type);
    if (type == ScalarType::Unit || type == ScalarType::Bool) return std::to_string(op.magnitude);
    if (floating_type(type)) return op.float_spelling + (type == ScalarType::F32 ? "f" : "");
    if (op.minimum_literal) {
        switch (type) {
        case ScalarType::I8: return "INT8_MIN";
        case ScalarType::I16: return "INT16_MIN";
        case ScalarType::I32: return "INT32_MIN";
        case ScalarType::I64: return "INT64_MIN";
        default: throw std::logic_error("invalid minimum literal type");
        }
    }
    std::string macro = signed_integer_type(type) ? "INT" : "UINT";
    macro += std::to_string(integer_width(type));
    macro += "_C(" + std::to_string(op.magnitude) + ")";
    return op.negative_literal ? "-" + macro : macro;
}

std::string bytes_c(std::string_view bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result = "\"";
    for (unsigned char byte : bytes) {
        result += "\\x";
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result + "\"";
}

std::string bound_c(ScalarType type, bool minimum) {
    if (type == ScalarType::USize) return minimum ? "0" : "SIZE_MAX";
    if (minimum && !signed_integer_type(type)) return "0";
    return std::string(signed_integer_type(type) ? "INT" : "UINT") +
           std::to_string(integer_width(type)) + (minimum ? "_MIN" : "_MAX");
}

const char* runtime = R"C(
#include <stdint.h>
#include <stddef.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <math.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
_Static_assert(sizeof(size_t) == 8 && _Alignof(size_t) == 8,
               "USize requires the 64-bit target layout model");
_Static_assert(CHAR_BIT == 8 && sizeof(void *) == 8 && _Alignof(void *) == 8,
               "L001 layout model requires 8-byte pointers");
_Static_assert(sizeof(_Bool) == 1 && _Alignof(_Bool) == 1 &&
               sizeof(int8_t) == 1 && _Alignof(int8_t) == 1 &&
               sizeof(uint8_t) == 1 && _Alignof(uint8_t) == 1 &&
               sizeof(int16_t) == 2 && _Alignof(int16_t) == 2 &&
               sizeof(uint16_t) == 2 && _Alignof(uint16_t) == 2 &&
               sizeof(int32_t) == 4 && _Alignof(int32_t) == 4 &&
               sizeof(uint32_t) == 4 && _Alignof(uint32_t) == 4 &&
               sizeof(int64_t) == 8 && _Alignof(int64_t) == 8 &&
               sizeof(uint64_t) == 8 && _Alignof(uint64_t) == 8 &&
               sizeof(float) == 4 && _Alignof(float) == 4 &&
               sizeof(double) == 8 && _Alignof(double) == 8,
               "L001 scalar target layout mismatch");
#ifdef _MSC_VER
#define L001_NORETURN __declspec(noreturn)
#else
#define L001_NORETURN _Noreturn
#endif
static L001_NORETURN void l001_trap(int line) {
    fprintf(stderr, "L001 runtime trap at source line %d\n", line);
    exit(101);
}
static L001_NORETURN void l001_panic(int line, const unsigned char* message, size_t length) {
    fprintf(stderr, "L001 runtime trap at source line %d: ", line);
    fwrite(message, 1, length, stderr);
    fputc('\n', stderr);
    exit(101);
}
#define L001_CHECKED_SIGNED(T, S, MIN, MAX) \
static T l001_add_##S(T a, T b, int line) { \
    if ((b > 0 && a > (T)((MAX) - b)) || (b < 0 && a < (T)((MIN) - b))) l001_trap(line); \
    return (T)(a + b); \
} \
static T l001_sub_##S(T a, T b, int line) { \
    if ((b < 0 && a > (T)((MAX) + b)) || (b > 0 && a < (T)((MIN) + b))) l001_trap(line); \
    return (T)(a - b); \
} \
static T l001_mul_##S(T a, T b, int line) { \
    if ((a > 0 && ((b > 0 && a > (MAX) / b) || (b < 0 && b < (MIN) / a))) || \
        (a < 0 && ((b > 0 && a < (MIN) / b) || (b < 0 && a < (MAX) / b)))) l001_trap(line); \
    return (T)(a * b); \
} \
static T l001_div_##S(T a, T b, int line) { \
    if (b == 0 || (a == (MIN) && b == -1)) l001_trap(line); \
    return a / b; \
} \
static T l001_mod_##S(T a, T b, int line) { \
    if (b == 0 || (a == (MIN) && b == -1)) l001_trap(line); \
    return a % b; \
} \
static T l001_neg_##S(T a, int line) { \
    if (a == (MIN)) l001_trap(line); return (T)-a; \
} \
static void l001_shift_##S(T count, int line) { \
    if (count >= (T)(sizeof(T) * 8)) l001_trap(line); \
}
#define L001_CHECKED_UNSIGNED(T, S, MAX) \
static T l001_add_##S(T a, T b, int line) { \
    if (a > (T)((MAX) - b)) l001_trap(line); return (T)(a + b); \
} \
static T l001_sub_##S(T a, T b, int line) { \
    if (a < b) l001_trap(line); return (T)(a - b); \
} \
static T l001_mul_##S(T a, T b, int line) { \
    if (b != 0 && a > (MAX) / b) l001_trap(line); return (T)(a * b); \
} \
static T l001_div_##S(T a, T b, int line) { \
    if (b == 0) l001_trap(line); return (T)(a / b); \
} \
static T l001_mod_##S(T a, T b, int line) { \
    if (b == 0) l001_trap(line); return (T)(a % b); \
} \
static T l001_neg_##S(T a, int line) { \
    if (a != 0) l001_trap(line); return 0; \
} \
static void l001_shift_##S(T count, int line) { \
    if (count >= (T)(sizeof(T) * 8)) l001_trap(line); \
}
// Signed wrapping uses bit copies so out-of-range unsigned-to-signed casts are avoided.
#define L001_WRAP_SIGNED(T, U, S) \
static T l001_wrap_add_##S(T a, T b) { U bits = (U)((uint64_t)(U)a + (uint64_t)(U)b); T result; memcpy(&result, &bits, sizeof result); return result; } \
static T l001_wrap_sub_##S(T a, T b) { U bits = (U)((uint64_t)(U)a - (uint64_t)(U)b); T result; memcpy(&result, &bits, sizeof result); return result; } \
static T l001_wrap_mul_##S(T a, T b) { U bits = (U)((uint64_t)(U)a * (uint64_t)(U)b); T result; memcpy(&result, &bits, sizeof result); return result; }
#define L001_WRAP_UNSIGNED(T, S) \
static T l001_wrap_add_##S(T a, T b) { return (T)((uint64_t)a + (uint64_t)b); } \
static T l001_wrap_sub_##S(T a, T b) { return (T)((uint64_t)a - (uint64_t)b); } \
static T l001_wrap_mul_##S(T a, T b) { return (T)((uint64_t)a * (uint64_t)b); }
L001_CHECKED_SIGNED(int8_t, i8, INT8_MIN, INT8_MAX)
L001_CHECKED_SIGNED(int16_t, i16, INT16_MIN, INT16_MAX)
L001_CHECKED_SIGNED(int32_t, i32, INT32_MIN, INT32_MAX)
L001_CHECKED_SIGNED(int64_t, i64, INT64_MIN, INT64_MAX)
L001_CHECKED_UNSIGNED(uint8_t, u8, UINT8_MAX)
L001_CHECKED_UNSIGNED(uint16_t, u16, UINT16_MAX)
L001_CHECKED_UNSIGNED(uint32_t, u32, UINT32_MAX)
L001_CHECKED_UNSIGNED(uint64_t, u64, UINT64_MAX)
L001_CHECKED_UNSIGNED(size_t, usize, SIZE_MAX)
L001_WRAP_SIGNED(int8_t, uint8_t, i8)
L001_WRAP_SIGNED(int16_t, uint16_t, i16)
L001_WRAP_SIGNED(int32_t, uint32_t, i32)
L001_WRAP_SIGNED(int64_t, uint64_t, i64)
L001_WRAP_UNSIGNED(uint8_t, u8)
L001_WRAP_UNSIGNED(uint16_t, u16)
L001_WRAP_UNSIGNED(uint32_t, u32)
L001_WRAP_UNSIGNED(uint64_t, u64)
L001_WRAP_UNSIGNED(size_t, usize)
)C";

} // namespace

MirCEmission emit_mir_c_sections(const MirProgram& program, const SourceSnapshot& source,
                                  bool external_linkage, std::function<int(Span)> source_line,
                                  bool library_mode, CEntryMode entry_mode) {
    if (library_mode && entry_mode == CEntryMode::Executable) entry_mode = CEntryMode::Library;
    verify_mir(program);
    if (source.bytes().size() != program.source_bytes ||
        SemanticModel::fingerprint(source) != program.document_hash)
        throw std::logic_error("MIR and source snapshot differ");
    std::map<SymbolId, const MirFunction*> names;
    for (const auto& function : program.functions) names.emplace(function.symbol, &function);
    std::ostringstream out;
    out << "/* Generated by L001, a RavenFrostStudios project. */\n"
        << "/* Generated by l001c MIR; target-specific private layout model: "
        << program.target_layout_model << ". Not a stable public ABI. */\n"
        << runtime << "\n";
    out << R"C(
#include <errno.h>
typedef struct l001_text_owner {
    size_t refs;
    size_t length;
    unsigned char bytes[];
} l001_text_owner;
typedef struct { const unsigned char *data; size_t length; l001_text_owner *owner; } l001_text;
_Static_assert(sizeof(l001_text) == 24 && _Alignof(l001_text) == 8 &&
               offsetof(l001_text, data) == 0 &&
               offsetof(l001_text, length) == 8 &&
               offsetof(l001_text, owner) == 16,
               "L001 Text target layout mismatch");
#ifndef L001_TEST_TEXT_REFCOUNT_MAX
#define L001_TEST_TEXT_REFCOUNT_MAX SIZE_MAX
#endif
static L001_NORETURN void l001_text_resource_trap(int line, const char *reason) {
    fprintf(stderr, "L001 Text %s at source line %d\n", reason, line);
    exit(102);
}
static int l001_valid_utf8(const unsigned char *bytes, size_t length) {
    for (size_t i = 0; i < length;) {
        unsigned char a = bytes[i];
        if (a < 0x80) { ++i; continue; }
        size_t width = a >= 0xc2 && a <= 0xdf ? 2 :
                       a >= 0xe0 && a <= 0xef ? 3 :
                       a >= 0xf0 && a <= 0xf4 ? 4 : 0;
        if (!width || width > length - i) return 0;
        for (size_t j = 1; j < width; ++j)
            if ((bytes[i + j] & 0xc0) != 0x80) return 0;
        unsigned char b = bytes[i + 1];
        if ((a == 0xe0 && b < 0xa0) || (a == 0xed && b > 0x9f) ||
            (a == 0xf0 && b < 0x90) || (a == 0xf4 && b > 0x8f)) return 0;
        i += width;
    }
    return 1;
}
static l001_text l001_text_allocate(size_t length, int line) {
    if (length > SIZE_MAX - sizeof(l001_text_owner))
        l001_text_resource_trap(line, "allocation overflow");
#ifdef L001_TEST_TEXT_FAIL_ALLOC
    l001_text_resource_trap(line, "out of memory");
#endif
    l001_text_owner *owner = (l001_text_owner *)malloc(sizeof(l001_text_owner) + length);
    if (!owner) l001_text_resource_trap(line, "out of memory");
    owner->refs = 1;
    owner->length = length;
#ifdef L001_TEST_TEXT_ALLOC_TRACE
    fprintf(stderr, "alloc:%zu\n", length);
#endif
    return (l001_text){owner->bytes, length, owner};
}
static l001_text l001_text_from_utf8(const unsigned char *bytes, size_t length, int line) {
    if (!bytes && length) l001_trap(line);
    if (!l001_valid_utf8(bytes, length)) l001_trap(line);
    l001_text result = l001_text_allocate(length, line);
    if (length) memcpy(result.owner->bytes, bytes, length);
    return result;
}
static int l001_text_try_copy_valid(const unsigned char *bytes, size_t length,
                                    l001_text *output) {
    if (length > SIZE_MAX - sizeof(l001_text_owner)) return EOVERFLOW;
#ifdef L001_TEST_TEXT_FAIL_ALLOC
    return ENOMEM;
#endif
    l001_text_owner *owner = (l001_text_owner *)malloc(sizeof(l001_text_owner) + length);
    if (!owner) return ENOMEM;
    owner->refs = 1;
    owner->length = length;
    if (length) memcpy(owner->bytes, bytes, length);
#ifdef L001_TEST_TEXT_ALLOC_TRACE
    fprintf(stderr, "alloc:%zu\n", length);
#endif
    *output = (l001_text){owner->bytes, length, owner};
    return 0;
}
static l001_text l001_text_clone(const l001_text *source, int line) {
    if (source->owner) {
        if (!source->owner->refs) l001_text_resource_trap(line, "refcount underflow");
        if (source->owner->refs >= L001_TEST_TEXT_REFCOUNT_MAX)
            l001_text_resource_trap(line, "refcount overflow");
        ++source->owner->refs;
    }
    return *source;
}
static uint64_t l001_text_byte_len(const l001_text *source) {
    return (uint64_t)source->length;
}
static uint8_t l001_text_equals(const l001_text *left, const l001_text *right) {
    return left->length == right->length &&
           (left->data == right->data || !memcmp(left->data, right->data, left->length));
}
static l001_text l001_text_concat(const l001_text *left, const l001_text *right, int line) {
    if (right->length > SIZE_MAX - left->length)
        l001_text_resource_trap(line, "allocation overflow");
    l001_text result = l001_text_allocate(left->length + right->length, line);
    if (left->length) memcpy(result.owner->bytes, left->data, left->length);
    if (right->length) memcpy(result.owner->bytes + left->length, right->data, right->length);
    return result;
}
static uint8_t l001_text_starts_with(const l001_text *haystack, const l001_text *prefix) {
    return haystack->length >= prefix->length &&
           (prefix->length == 0 || memcmp(haystack->data, prefix->data, prefix->length) == 0);
}
static uint8_t l001_text_ends_with(const l001_text *haystack, const l001_text *suffix) {
    return haystack->length >= suffix->length &&
           (suffix->length == 0 ||
            memcmp(haystack->data + (haystack->length - suffix->length), suffix->data, suffix->length) == 0);
}
static uint8_t l001_text_contains(const l001_text *haystack, const l001_text *needle) {
    if (needle->length == 0) return 1;
    if (needle->length > haystack->length) return 0;
    size_t limit = haystack->length - needle->length;
    for (size_t i = 0; i <= limit; ++i) {
        if (haystack->data[i] == needle->data[0] &&
            memcmp(haystack->data + i, needle->data, needle->length) == 0)
            return 1;
    }
    return 0;
}
static int l001_is_ascii_space(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}
static l001_text l001_text_trim(const l001_text *source, int line) {
    size_t start = 0;
    size_t end = source->length;
    while (start < end && l001_is_ascii_space(source->data[start])) ++start;
    while (end > start && l001_is_ascii_space(source->data[end - 1])) --end;
    size_t len = end - start;
    l001_text res = l001_text_allocate(len, line);
    if (len) memcpy(res.owner->bytes, source->data + start, len);
    return res;
}
typedef struct { unsigned char *data; size_t length; size_t capacity; } l001_fs_buffer;
)C";
    bool uses_io_mock = false;
    TypeId ref_io_mock = SemanticModel::intern_type("&IoMock");
    TypeId mut_io_mock = SemanticModel::intern_type("&mut IoMock");
    auto is_io_mock_or_ref = [&](TypeId t) {
        return t == io_mock_type() || t == ref_io_mock || t == mut_io_mock;
    };
    for (const auto& record : program.records)
        for (const auto& f : record.fields) if (is_io_mock_or_ref(f.type)) uses_io_mock = true;
    for (const auto& en : program.enums)
        for (const auto& v : en.variants)
            for (TypeId p : v.payload) if (is_io_mock_or_ref(p)) uses_io_mock = true;
    for (const auto& arr : program.arrays)
        if (is_io_mock_or_ref(arr.element)) uses_io_mock = true;
    for (const auto& m : program.maps)
        if (is_io_mock_or_ref(m.value)) uses_io_mock = true;
    for (const auto& fn : program.functions) {
        if (is_io_mock_or_ref(fn.result_type)) uses_io_mock = true;
        for (const auto& p : fn.parameters) if (is_io_mock_or_ref(p.type)) uses_io_mock = true;
        for (const auto& o : fn.owners) if (is_io_mock_or_ref(o.type)) uses_io_mock = true;
        for (const auto& blk : fn.blocks)
            for (const auto& op : blk.operations)
                if (op.kind == MirOpKind::IoMock || is_io_mock_or_ref(op.type)) uses_io_mock = true;
    }
    if (uses_io_mock)
        for (const char* part : kL001IoMockRuntimeC17Parts) out << part;
    out << R"C(extern int l001_process_argc;
extern char **l001_process_argv;
static L001_NORETURN void l001_console_write_failure(int line) {
    fprintf(stderr, "L001 console write failure at source line %d\n", line);
    exit(102);
}
static void l001_console_print_i64(FILE *stream, int64_t value, int line) {
#ifdef L001_HAS_IO_MOCK
    if (l001_active_io_mock) {
        char buf[32];
        int n = snprintf(buf, sizeof(buf), "%" PRId64 "\n", value);
        if (n < 0 || !l001_io_mock_append_console(l001_active_io_mock, stream == stderr,
                                                  (const unsigned char *)buf, (size_t)n))
            l001_console_write_failure(line);
        return;
    }
#endif
    if (fprintf(stream, "%" PRId64 "\n", value) < 0 || fflush(stream) == EOF)
        l001_console_write_failure(line);
}
static void l001_console_print_usize(FILE *stream, size_t value, int line) {
#ifdef L001_HAS_IO_MOCK
    if (l001_active_io_mock) {
        char buf[32];
        int n = snprintf(buf, sizeof(buf), "%zu\n", value);
        if (n < 0 || !l001_io_mock_append_console(l001_active_io_mock, stream == stderr,
                                                  (const unsigned char *)buf, (size_t)n))
            l001_console_write_failure(line);
        return;
    }
#endif
    if (fprintf(stream, "%zu\n", value) < 0 || fflush(stream) == EOF)
        l001_console_write_failure(line);
}
static void l001_console_print_text(FILE *stream, const l001_text *value, int line) {
#ifdef L001_HAS_IO_MOCK
    if (l001_active_io_mock) {
        unsigned char nl = '\n';
        if ((value->length && !l001_io_mock_append_console(l001_active_io_mock, stream == stderr,
                                                           value->data, value->length)) ||
            !l001_io_mock_append_console(l001_active_io_mock, stream == stderr, &nl, 1))
            l001_console_write_failure(line);
        return;
    }
#endif
    if ((value->length && fwrite(value->data, 1, value->length, stream) != value->length) ||
        fputc('\n', stream) == EOF || fflush(stream) == EOF)
        l001_console_write_failure(line);
}
static int l001_fs_path(const l001_text *path, char **output) {
    if (path->length && memchr(path->data, 0, path->length)) return EINVAL;
    if (path->length == SIZE_MAX) return ENAMETOOLONG;
    char *copy = (char *)malloc(path->length + 1);
    if (!copy) return ENOMEM;
    if (path->length) memcpy(copy, path->data, path->length);
    copy[path->length] = 0;
    *output = copy;
    return 0;
}
static int l001_fs_read(const l001_text *path, l001_fs_buffer *output) {
#ifdef L001_HAS_IO_MOCK
    if (l001_active_io_mock) return l001_io_mock_fs_read(l001_active_io_mock, path, output);
#endif
    char *name = NULL;
    int error = l001_fs_path(path, &name);
    if (error) return error;
    FILE *file = fopen(name, "rb");
    error = file ? 0 : (errno ? errno : EIO);
    free(name);
    if (error) return error;
    *output = (l001_fs_buffer){NULL, 0, 0};
    unsigned char chunk[4096];
    for (;;) {
        size_t count = fread(chunk, 1, sizeof(chunk), file);
        if (count) {
            if (count > SIZE_MAX - output->length) { error = EOVERFLOW; break; }
            size_t required = output->length + count;
            if (required > output->capacity) {
                size_t next = output->capacity ? output->capacity : sizeof(chunk);
                while (next < required) {
                    if (next > SIZE_MAX / 2) { next = required; break; }
                    next *= 2;
                }
                unsigned char *grown = (unsigned char *)realloc(output->data, next);
                if (!grown) { error = ENOMEM; break; }
                output->data = grown;
                output->capacity = next;
            }
            memcpy(output->data + output->length, chunk, count);
            output->length = required;
        }
        if (count < sizeof(chunk)) {
            if (ferror(file)) error = errno ? errno : EIO;
            break;
        }
    }
    if (fclose(file) != 0 && !error) error = errno ? errno : EIO;
    if (error) {
        free(output->data);
        *output = (l001_fs_buffer){NULL, 0, 0};
    }
    return error;
}
static int l001_fs_write(const l001_text *path, const unsigned char *bytes, size_t length) {
#ifdef L001_HAS_IO_MOCK
    if (l001_active_io_mock) return l001_io_mock_fs_write(l001_active_io_mock, path, bytes, length);
#endif
    char *name = NULL;
    int error = l001_fs_path(path, &name);
    if (error) return error;
    FILE *file = fopen(name, "wb");
    error = file ? 0 : (errno ? errno : EIO);
    free(name);
    if (error) return error;
    if (length && fwrite(bytes, 1, length, file) != length)
        error = errno ? errno : EIO;
    if (fflush(file) != 0 && !error) error = errno ? errno : EIO;
    if (fclose(file) != 0 && !error) error = errno ? errno : EIO;
    return error;
}
)C";
    out << R"C(typedef struct {
    FILE *handle;
    uint8_t closed;
    uint8_t writable;
} l001_file;
_Static_assert(sizeof(l001_file) == 16 && _Alignof(l001_file) == 8, "L001 File layout mismatch");
#ifndef L001_SLICE_TYPES_DEFINED
#define L001_SLICE_TYPES_DEFINED
typedef struct { const uint8_t *data; size_t length; } l001_slice_const_bool;
typedef struct { uint8_t *data; size_t length; } l001_slice_mut_bool;
typedef struct { const int8_t *data; size_t length; } l001_slice_const_i8;
typedef struct { int8_t *data; size_t length; } l001_slice_mut_i8;
typedef struct { const int16_t *data; size_t length; } l001_slice_const_i16;
typedef struct { int16_t *data; size_t length; } l001_slice_mut_i16;
typedef struct { const int32_t *data; size_t length; } l001_slice_const_i32;
typedef struct { int32_t *data; size_t length; } l001_slice_mut_i32;
typedef struct { const int64_t *data; size_t length; } l001_slice_const_i64;
typedef struct { int64_t *data; size_t length; } l001_slice_mut_i64;
typedef struct { const uint8_t *data; size_t length; } l001_slice_const_u8;
typedef struct { uint8_t *data; size_t length; } l001_slice_mut_u8;
typedef struct { const uint16_t *data; size_t length; } l001_slice_const_u16;
typedef struct { uint16_t *data; size_t length; } l001_slice_mut_u16;
typedef struct { const uint32_t *data; size_t length; } l001_slice_const_u32;
typedef struct { uint32_t *data; size_t length; } l001_slice_mut_u32;
typedef struct { const uint64_t *data; size_t length; } l001_slice_const_u64;
typedef struct { uint64_t *data; size_t length; } l001_slice_mut_u64;
typedef struct { const size_t *data; size_t length; } l001_slice_const_usize;
typedef struct { size_t *data; size_t length; } l001_slice_mut_usize;
typedef struct { const float *data; size_t length; } l001_slice_const_f32;
typedef struct { float *data; size_t length; } l001_slice_mut_f32;
typedef struct { const double *data; size_t length; } l001_slice_const_f64;
typedef struct { double *data; size_t length; } l001_slice_mut_f64;
#endif
static int l001_file_open(const l001_text *path, int writable, l001_file *output) {
    *output = (l001_file){NULL, 1, 0};
#ifdef L001_HAS_IO_MOCK
    if (l001_active_io_mock) return ENOSYS;
#endif
    char *name = NULL;
    int error = l001_fs_path(path, &name);
    if (error) return error;
    FILE *file = fopen(name, writable ? "wb" : "rb");
    error = file ? 0 : (errno ? errno : EIO);
    free(name);
    if (error) return error;
    output->handle = file;
    output->closed = 0;
    output->writable = writable ? 1 : 0;
    return 0;
}
static int l001_file_read_chunk(l001_file *file, size_t max_bytes, l001_fs_buffer *output) {
    *output = (l001_fs_buffer){NULL, 0, 0};
    if (!file || !file->handle || file->closed || file->writable) return EBADF;
    if (max_bytes == 0) return 0;
#ifdef L001_TEST_FILE_FAIL_ALLOC
    return ENOMEM;
#endif
    unsigned char *buf = (unsigned char *)malloc(max_bytes);
    if (!buf) return ENOMEM;
    size_t got = fread(buf, 1, max_bytes, file->handle);
    if (got < max_bytes && ferror(file->handle)) {
        int error = errno ? errno : EIO;
        free(buf);
        return error;
    }
    if (got == 0) {
        free(buf);
        return 0;
    }
    output->data = buf;
    output->length = got;
    output->capacity = max_bytes;
    return 0;
}
static int l001_file_write_chunk(l001_file *file, const unsigned char *bytes, size_t length, size_t *written) {
    *written = 0;
    if (!file || !file->handle || file->closed || !file->writable) return EBADF;
    if (length == 0) return 0;
    size_t put = fwrite(bytes, 1, length, file->handle);
    if (put != length) return errno ? errno : EIO;
    *written = put;
    return 0;
}
static int l001_file_flush(l001_file *file) {
    if (!file || !file->handle || file->closed) return EBADF;
    if (!file->writable) return 0;
    if (fflush(file->handle) != 0) return errno ? errno : EIO;
    return 0;
}
static int l001_file_close(l001_file file) {
    if (!file.handle || file.closed) return EBADF;
    int error = 0;
    if (file.writable && fflush(file.handle) != 0) error = errno ? errno : EIO;
    if (fclose(file.handle) != 0 && !error) error = errno ? errno : EIO;
#ifdef L001_TEST_RESOURCE_TRACE
    fprintf(stderr, "resource_close:file\n");
#endif
    return error;
}
static int l001_num_parse_decimal(const l001_text *source, uint64_t maximum,
                                  int signed_target, uint64_t *magnitude, int *negative) {
    if (!source || !source->length) return 1;
    size_t index = 0;
    *negative = source->data[0] == '-';
    if (*negative || source->data[0] == '+') ++index;
    if (index == source->length) return 1;
    uint64_t limit = maximum + (signed_target && *negative ? UINT64_C(1) : UINT64_C(0));
    uint64_t value = 0;
    int malformed = 0, overflow = 0;
    for (; index < source->length; ++index) {
        unsigned char byte = source->data[index];
        if (byte < '0' || byte > '9') { malformed = 1; continue; }
        unsigned digit = (unsigned)(byte - '0');
        if (!overflow) {
            if (value > limit / 10 ||
                (value == limit / 10 && digit > limit % 10)) overflow = 1;
            else value = value * 10 + digit;
        }
    }
    if (malformed) return 1;
    if (overflow || (*negative && !signed_target)) return 2;
    *magnitude = value;
    return 0;
}
static l001_text l001_num_format_i64(int64_t value, int line) {
    char buffer[64];
    int length = snprintf(buffer, sizeof(buffer), "%" PRId64, value);
    if (length < 0 || (size_t)length >= sizeof(buffer)) l001_text_resource_trap(line, "format failure");
    return l001_text_from_utf8((const unsigned char *)buffer, (size_t)length, line);
}
static l001_text l001_num_format_u64(uint64_t value, int line) {
    char buffer[64];
    int length = snprintf(buffer, sizeof(buffer), "%" PRIu64, value);
    if (length < 0 || (size_t)length >= sizeof(buffer)) l001_text_resource_trap(line, "format failure");
    return l001_text_from_utf8((const unsigned char *)buffer, (size_t)length, line);
}
static l001_text l001_num_format_f32(float value, int line) {
    char buffer[64];
    int length = snprintf(buffer, sizeof(buffer), "%.9g", (double)value);
    if (length < 0 || (size_t)length >= sizeof(buffer)) l001_text_resource_trap(line, "format failure");
    return l001_text_from_utf8((const unsigned char *)buffer, (size_t)length, line);
}
static l001_text l001_num_format_f64(double value, int line) {
    char buffer[64];
    int length = snprintf(buffer, sizeof(buffer), "%.17g", value);
    if (length < 0 || (size_t)length >= sizeof(buffer)) l001_text_resource_trap(line, "format failure");
    return l001_text_from_utf8((const unsigned char *)buffer, (size_t)length, line);
}
static void l001_text_release(l001_text value) {
    if (!value.owner) return;
    if (!value.owner->refs) l001_text_resource_trap(0, "refcount underflow");
    if (--value.owner->refs == 0) {
#ifdef L001_TEST_TEXT_ALLOC_TRACE
        fprintf(stderr, "free:%zu\n", value.owner->length);
#endif
        free(value.owner);
    }
}
static L001_NORETURN void l001_array_resource_trap(int line, const char *reason) {
    fprintf(stderr, "L001 Array %s at source line %d\n", reason, line);
    exit(102);
}
static void *l001_array_grow(void *data, size_t length, size_t *capacity,
                             size_t additional, size_t element_size, int line) {
    if (!element_size || additional > SIZE_MAX - length)
        l001_array_resource_trap(line, "capacity overflow");
    size_t required = length + additional;
    size_t maximum = SIZE_MAX / element_size;
    if (required > maximum) l001_array_resource_trap(line, "capacity overflow");
    if (required <= *capacity) return data;
    size_t next = *capacity ? *capacity : 4;
    if (next > maximum) next = maximum;
    while (next < required) {
        if (next > maximum / 2) { next = maximum; break; }
        next *= 2;
    }
    if (next < required) l001_array_resource_trap(line, "capacity overflow");
#ifdef L001_TEST_ARRAY_FAIL_ALLOC
    l001_array_resource_trap(line, "out of memory");
#endif
    void *grown = realloc(data, next * element_size);
    if (!grown) l001_array_resource_trap(line, "out of memory");
#ifdef L001_TEST_ARRAY_ALLOC_TRACE
    fprintf(stderr, "array_alloc:%zu\n", next);
#endif
    *capacity = next;
    return grown;
}
)C";
    bool uses_tensor = false;
    for (const auto& record : program.records)
        for (const auto& f : record.fields) if (f.type == tensor_type()) uses_tensor = true;
    for (const auto& en : program.enums)
        for (const auto& v : en.variants)
            for (TypeId p : v.payload) if (p == tensor_type()) uses_tensor = true;
    for (const auto& arr : program.arrays)
        if (arr.element == tensor_type()) uses_tensor = true;
    for (const auto& m : program.maps)
        if (m.value == tensor_type()) uses_tensor = true;
    for (const auto& fn : program.functions) {
        if (fn.result_type == tensor_type()) uses_tensor = true;
        for (const auto& p : fn.parameters) if (p.type == tensor_type()) uses_tensor = true;
        for (const auto& o : fn.owners) if (o.type == tensor_type()) uses_tensor = true;
        for (const auto& blk : fn.blocks)
            for (const auto& op : blk.operations)
                if (op.kind == MirOpKind::Tensor || op.type == tensor_type()) uses_tensor = true;
    }
    if (uses_tensor) {
        for (const char* part : kL001TensorRuntimeC17Parts) out << part;
        for (const char* part : kL001TensorGpuRuntimeC17Parts) out << part;
    }
    bool uses_json = false;
    for (const auto& record : program.records)
        for (const auto& f : record.fields) if (f.type == json_type()) uses_json = true;
    for (const auto& en : program.enums)
        for (const auto& v : en.variants)
            for (TypeId p : v.payload) if (p == json_type()) uses_json = true;
    for (const auto& arr : program.arrays)
        if (arr.element == json_type()) uses_json = true;
    for (const auto& m : program.maps)
        if (m.value == json_type()) uses_json = true;
    for (const auto& fn : program.functions) {
        if (fn.result_type == json_type()) uses_json = true;
        for (const auto& p : fn.parameters) if (p.type == json_type()) uses_json = true;
        for (const auto& o : fn.owners) if (o.type == json_type()) uses_json = true;
        for (const auto& blk : fn.blocks)
            for (const auto& op : blk.operations)
                if (op.kind == MirOpKind::Json || op.type == json_type()) uses_json = true;
    }
    if (uses_json)
        for (const char* part : kL001JsonRuntimeC17Parts) out << part;
    bool uses_env = false;
    bool uses_path = false;
    bool uses_fs_dir = false;
    for (const auto& fn : program.functions)
        for (const auto& blk : fn.blocks)
            for (const auto& op : blk.operations) {
                if (op.kind == MirOpKind::Env) uses_env = true;
                if (op.kind == MirOpKind::Path) uses_path = true;
                if (op.kind == MirOpKind::Fs &&
                    (op.arithmetic_op == "exists" || op.arithmetic_op == "is_file" ||
                     op.arithmetic_op == "is_dir" || op.arithmetic_op == "mkdir_all" ||
                     op.arithmetic_op == "list_dir"))
                    uses_fs_dir = true;
            }
    if (uses_env) {
        out << R"C(
#ifdef _WIN32
#include <direct.h>
#define l001_host_getcwd _getcwd
#else
#include <unistd.h>
#define l001_host_getcwd getcwd
#endif
static int l001_env_var(const l001_text *name, l001_text *out, int line) {
    *out = (l001_text){NULL, 0, NULL};
#ifdef L001_HAS_IO_MOCK
    if (l001_active_io_mock) return l001_io_mock_env_get(l001_active_io_mock, name, out, line);
#endif
    if (!name || name->length == 0) return 0;
    if (memchr(name->data, 0, name->length) || memchr(name->data, '=', name->length)) return 0;
    if (name->length == SIZE_MAX) l001_text_resource_trap(line, "allocation overflow");
    char *key = (char *)malloc(name->length + 1);
    if (!key) l001_text_resource_trap(line, "out of memory");
    memcpy(key, name->data, name->length);
    key[name->length] = 0;
    const char *val = getenv(key);
    free(key);
    if (!val) return 0;
    *out = l001_text_from_utf8((const unsigned char *)val, strlen(val), line);
    return 1;
}
static int l001_env_current_dir(l001_text *out) {
    *out = (l001_text){NULL, 0, NULL};
#ifdef L001_HAS_IO_MOCK
    if (l001_active_io_mock) return l001_io_mock_cwd_get(l001_active_io_mock, out);
#endif
    size_t cap = 256;
    for (;;) {
        char *buf = (char *)malloc(cap);
        if (!buf) return ENOMEM;
        errno = 0;
        if (l001_host_getcwd(buf, (int)cap < 0 ? 0 : cap)) {
            size_t len = strlen(buf);
            int err = 0;
            if (!l001_valid_utf8((const unsigned char *)buf, len)) err = EILSEQ;
            else err = l001_text_try_copy_valid((const unsigned char *)buf, len, out);
            free(buf);
            return err;
        }
        int err = errno ? errno : EIO;
        free(buf);
        if (err != ERANGE) return err;
        if (cap > (size_t)1048576) return ENAMETOOLONG;
        cap *= 2;
    }
}
)C";
    }
    if (uses_fs_dir) {
        out << R"C(
#ifdef _WIN32
#include <sys/stat.h>
#include <direct.h>
#include <io.h>
static int l001_fs_is_sep(char c) { return c == '/' || c == '\\'; }
static int l001_fs_stat_kind(const char *name) {
    struct _stat st;
    if (_stat(name, &st) != 0) return 0;
    if ((st.st_mode & _S_IFDIR) != 0) return 2;
    if ((st.st_mode & _S_IFREG) != 0) return 1;
    return 3;
}
static int l001_host_mkdir(const char *name) { return _mkdir(name); }
#else
#include <sys/stat.h>
#include <dirent.h>
static int l001_fs_is_sep(char c) { return c == '/'; }
static int l001_fs_stat_kind(const char *name) {
    struct stat st;
    if (stat(name, &st) != 0) return 0;
    if (S_ISDIR(st.st_mode)) return 2;
    if (S_ISREG(st.st_mode)) return 1;
    return 3;
}
static int l001_host_mkdir(const char *name) { return mkdir(name, 0777); }
#endif
static uint8_t l001_fs_exists(const l001_text *path) {
#ifdef L001_HAS_IO_MOCK
    if (l001_active_io_mock) return l001_io_mock_fs_exists(l001_active_io_mock, path);
#endif
    if (!path || path->length == 0) return 0;
    char *name = NULL;
    if (l001_fs_path(path, &name) != 0) return 0;
    int kind = l001_fs_stat_kind(name);
    free(name);
    return kind != 0 ? 1 : 0;
}
static uint8_t l001_fs_is_file(const l001_text *path) {
#ifdef L001_HAS_IO_MOCK
    if (l001_active_io_mock) return l001_io_mock_fs_is_file(l001_active_io_mock, path);
#endif
    if (!path || path->length == 0) return 0;
    char *name = NULL;
    if (l001_fs_path(path, &name) != 0) return 0;
    int kind = l001_fs_stat_kind(name);
    free(name);
    return kind == 1 ? 1 : 0;
}
static uint8_t l001_fs_is_dir(const l001_text *path) {
#ifdef L001_HAS_IO_MOCK
    if (l001_active_io_mock) return l001_io_mock_fs_is_dir(l001_active_io_mock, path);
#endif
    if (!path || path->length == 0) return 0;
    char *name = NULL;
    if (l001_fs_path(path, &name) != 0) return 0;
    int kind = l001_fs_stat_kind(name);
    free(name);
    return kind == 2 ? 1 : 0;
}
static int l001_fs_mkdir_all(const l001_text *path) {
#ifdef L001_HAS_IO_MOCK
    if (l001_active_io_mock) return l001_io_mock_fs_mkdir_all(l001_active_io_mock, path);
#endif
    if (!path || path->length == 0) return ENOENT;
    char *name = NULL;
    int err = l001_fs_path(path, &name);
    if (err) return err;
    size_t len = path->length;
    size_t min_len = 0;
    if (len > 0 && l001_fs_is_sep(name[0])) min_len = 1;
#ifdef _WIN32
    if (len >= 2 &&
        ((name[0] >= 'A' && name[0] <= 'Z') || (name[0] >= 'a' && name[0] <= 'z')) &&
        name[1] == ':')
        min_len = (len >= 3 && l001_fs_is_sep(name[2])) ? 3 : 2;
#endif
    while (len > min_len && l001_fs_is_sep(name[len - 1])) name[--len] = '\0';
    if (len <= min_len) {
        int kind = l001_fs_stat_kind(name);
        free(name);
        return kind == 2 ? 0 : (kind ? EEXIST : ENOENT);
    }
    size_t i = min_len;
    while (i < len) {
        while (i < len && l001_fs_is_sep(name[i])) ++i;
        if (i >= len) break;
        size_t j = i;
        while (j < len && !l001_fs_is_sep(name[j])) ++j;
        char saved = name[j];
        name[j] = '\0';
        if (l001_host_mkdir(name) != 0) {
            int e = errno ? errno : EIO;
            if (e == EEXIST) {
                if (l001_fs_stat_kind(name) != 2) {
                    err = (j == len) ? EEXIST : ENOTDIR;
                    name[j] = saved;
                    break;
                }
            } else {
                err = e;
                name[j] = saved;
                break;
            }
        }
        name[j] = saved;
        i = j;
    }
    free(name);
    return err;
}
static int l001_fs_text_cmp(const void *a, const void *b) {
    const l001_text *ta = (const l001_text *)a;
    const l001_text *tb = (const l001_text *)b;
    size_t n = ta->length < tb->length ? ta->length : tb->length;
    int cmp = n ? memcmp(ta->data, tb->data, n) : 0;
    if (cmp != 0) return cmp;
    return ta->length < tb->length ? -1 : (ta->length > tb->length ? 1 : 0);
}
static int l001_fs_list_dir_append(l001_text **items, size_t *len, size_t *cap, const char *ename) {
    if (ename[0] == '.' && (ename[1] == '\0' || (ename[1] == '.' && ename[2] == '\0'))) return 0;
    size_t elen = strlen(ename);
    if (!l001_valid_utf8((const unsigned char *)ename, elen)) return EILSEQ;
    if (*len == *cap) {
        size_t next = *cap ? (*cap > SIZE_MAX / 2 ? *cap + 1 : *cap * 2) : 8;
        if (next > SIZE_MAX / sizeof(l001_text)) return EOVERFLOW;
        l001_text *grown = (l001_text *)realloc(*items, next * sizeof(l001_text));
        if (!grown) return ENOMEM;
        *items = grown;
        *cap = next;
    }
    l001_text item = {NULL, 0, NULL};
    int err = l001_text_try_copy_valid((const unsigned char *)ename, elen, &item);
    if (err) return err;
    (*items)[(*len)++] = item;
    return 0;
}
static int l001_fs_list_dir(const l001_text *path, l001_text **out_items, size_t *out_len, size_t *out_cap) {
    *out_items = NULL;
    *out_len = 0;
    *out_cap = 0;
#ifdef L001_HAS_IO_MOCK
    if (l001_active_io_mock) return l001_io_mock_fs_list_dir(l001_active_io_mock, path, out_items, out_len, out_cap);
#endif
    if (!path || path->length == 0) return ENOENT;
    char *name = NULL;
    int err = l001_fs_path(path, &name);
    if (err) return err;
    l001_text *items = NULL;
    size_t len = 0, cap = 0;
#ifdef _WIN32
    int kind = l001_fs_stat_kind(name);
    if (kind != 2) { free(name); return kind == 0 ? ENOENT : ENOTDIR; }
    size_t nlen = strlen(name);
    char *pattern = (char *)malloc(nlen + 3);
    if (!pattern) { free(name); return ENOMEM; }
    memcpy(pattern, name, nlen);
    size_t p = nlen;
    if (p > 0 && !l001_fs_is_sep(pattern[p - 1])) pattern[p++] = '\\';
    pattern[p++] = '*';
    pattern[p] = '\0';
    free(name);
    struct _finddata_t fd;
    intptr_t handle = _findfirst(pattern, &fd);
    free(pattern);
    if (handle == -1) {
        err = errno == ENOENT ? 0 : (errno ? errno : EIO);
    } else {
        do {
            err = l001_fs_list_dir_append(&items, &len, &cap, fd.name);
            if (err) break;
        } while (_findnext(handle, &fd) == 0);
        if (!err && errno != ENOENT && errno != 0) err = errno;
        _findclose(handle);
    }
#else
    DIR *dir = opendir(name);
    if (!dir) { err = errno ? errno : EIO; free(name); return err; }
    free(name);
    for (;;) {
        errno = 0;
        struct dirent *ent = readdir(dir);
        if (!ent) {
            if (errno) err = errno;
            break;
        }
        err = l001_fs_list_dir_append(&items, &len, &cap, ent->d_name);
        if (err) break;
    }
    if (closedir(dir) != 0 && !err) err = errno ? errno : EIO;
#endif
    if (err) {
        for (size_t i = 0; i < len; ++i) l001_text_release(items[i]);
        free(items);
        return err;
    }
    if (len > 1) qsort(items, len, sizeof(l001_text), l001_fs_text_cmp);
    *out_items = items;
    *out_len = len;
    *out_cap = cap;
    return 0;
}
)C";
    }
    if (uses_path) {
        out << R"C(
static uint8_t l001_path_is_absolute(const l001_text *path) {
    return (path && path->length > 0 && path->data[0] == '/') ? 1 : 0;
}
static l001_text l001_path_join(const l001_text *base, const l001_text *child, int line) {
    if (!child || child->length == 0) return l001_text_clone(base, line);
    if (child->data[0] == '/' || !base || base->length == 0) return l001_text_clone(child, line);
    int has_sep = base->data[base->length - 1] == '/';
    size_t extra = has_sep ? 0U : 1U;
    if (child->length > SIZE_MAX - base->length - extra)
        l001_text_resource_trap(line, "allocation overflow");
    size_t total = base->length + extra + child->length;
    l001_text res = l001_text_allocate(total, line);
    memcpy(res.owner->bytes, base->data, base->length);
    if (!has_sep) res.owner->bytes[base->length] = '/';
    memcpy(res.owner->bytes + base->length + extra, child->data, child->length);
    return res;
}
static size_t l001_path_trim_trailing_slashes(const unsigned char *data, size_t len) {
    while (len > 0 && data[len - 1] == '/') --len;
    return len;
}
static int l001_path_file_name_span(const l001_text *path, size_t *start_out, size_t *len_out) {
    if (!path || path->length == 0) return 0;
    size_t end = l001_path_trim_trailing_slashes(path->data, path->length);
    if (end == 0) return 0;
    size_t start = end;
    while (start > 0 && path->data[start - 1] != '/') --start;
    size_t n = end - start;
    if ((n == 1 && path->data[start] == '.') ||
        (n == 2 && path->data[start] == '.' && path->data[start + 1] == '.'))
        return 0;
    *start_out = start;
    *len_out = n;
    return 1;
}
static int l001_path_file_name(const l001_text *path, l001_text *out, int line) {
    *out = (l001_text){NULL, 0, NULL};
    size_t start = 0, n = 0;
    if (!l001_path_file_name_span(path, &start, &n)) return 0;
    l001_text res = l001_text_allocate(n, line);
    memcpy(res.owner->bytes, path->data + start, n);
    *out = res;
    return 1;
}
static int l001_path_parent(const l001_text *path, l001_text *out, int line) {
    *out = (l001_text){NULL, 0, NULL};
    if (!path || path->length == 0) return 0;
    size_t end = l001_path_trim_trailing_slashes(path->data, path->length);
    if (end == 0) return 0;
    size_t slash = end;
    while (slash > 0 && path->data[slash - 1] != '/') --slash;
    if (slash == 0) return 0;
    size_t p_end = l001_path_trim_trailing_slashes(path->data, slash);
    if (p_end == 0) {
        l001_text res = l001_text_allocate(1, line);
        res.owner->bytes[0] = '/';
        *out = res;
        return 1;
    }
    l001_text res = l001_text_allocate(p_end, line);
    memcpy(res.owner->bytes, path->data, p_end);
    *out = res;
    return 1;
}
static int l001_path_extension(const l001_text *path, l001_text *out, int line) {
    *out = (l001_text){NULL, 0, NULL};
    size_t start = 0, n = 0;
    if (!l001_path_file_name_span(path, &start, &n)) return 0;
    size_t dot = n;
    for (size_t i = n; i > 0; --i) {
        if (path->data[start + i - 1] == '.') { dot = i - 1; break; }
    }
    if (dot == n || dot == 0 || dot + 1 == n) return 0;
    size_t ext_len = n - (dot + 1);
    l001_text res = l001_text_allocate(ext_len, line);
    memcpy(res.owner->bytes, path->data + start + dot + 1, ext_len);
    *out = res;
    return 1;
}
)C";
    }
    if (!program.maps.empty()) {
        out << R"C(
static L001_NORETURN void l001_map_resource_trap(int line, const char *reason) {
    fprintf(stderr, "L001 Map %s at source line %d\n", reason, line);
    exit(102);
}
static uint64_t l001_hash_bytes(const unsigned char *data, size_t len) {
    uint64_t h = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < len; ++i) {
        h ^= (uint64_t)data[i];
        h *= UINT64_C(1099511628211);
    }
    return h;
}
static uint64_t l001_hash_u64(uint64_t x) {
    x ^= x >> 30;
    x *= UINT64_C(0xbf58476d1ce4e5b9);
    x ^= x >> 27;
    x *= UINT64_C(0x94d049bb133111eb);
    x ^= x >> 31;
    return x;
}
)C";
    }
    std::map<TypeId, const HirRecordLayout*> layouts;
    std::map<TypeId, const HirEnumLayout*> enum_layouts;
    std::map<TypeId, const HirArrayLayout*> arrays;
    std::map<TypeId, const HirMapLayout*> maps;
    for (const auto& record : program.records) layouts.emplace(record.type, &record);
    for (const auto& enumeration : program.enums) enum_layouts.emplace(enumeration.type, &enumeration);
    for (const auto& array : program.arrays) arrays.emplace(array.type, &array);
    for (const auto& map : program.maps) maps.emplace(map.type, &map);
    std::set<TypeId> emitted_types;
    auto is_emitted_agg = [&](TypeId t) {
        return layouts.contains(t) || enum_layouts.contains(t) ||
               arrays.contains(t) || maps.contains(t);
    };
    std::function<void(TypeId)> emit_type = [&](TypeId type) {
        if (emitted_types.contains(type)) return;
        if (arrays.contains(type)) {
            TypeId element = arrays.at(type)->element;
            if (is_emitted_agg(element)) emit_type(element);
            out << "typedef struct { " << c_type(element, program)
                << " *data; size_t length; size_t capacity; } " << c_type(type, program) << ";\n";
        } else if (maps.contains(type)) {
            TypeId key = maps.at(type)->key;
            TypeId val = maps.at(type)->value;
            if (is_emitted_agg(key)) emit_type(key);
            if (is_emitted_agg(val)) emit_type(val);
            out << "typedef struct { " << c_type(key, program) << " *keys; "
                << c_type(val, program) << " *values; size_t length; size_t capacity; "
                << "size_t *buckets; size_t bucket_capacity; size_t bucket_used; } "
                << c_type(type, program) << ";\n";
        } else if (layouts.contains(type)) {
            const auto& record = *layouts.at(type);
            for (const auto& field : record.fields)
                if (is_emitted_agg(field.type)) emit_type(field.type);
            out << "typedef struct {\n";
            if (record.fields.empty()) out << "    uint8_t l001_empty;\n";
            for (const auto& field : record.fields)
                out << "    " << c_type(field.type, program) << " " << field_name(field.name) << ";\n";
            out << "} " << c_type(type, program) << ";\n";
        } else {
            const auto& enumeration = *enum_layouts.at(type);
            for (const auto& variant : enumeration.variants)
                for (TypeId payload : variant.payload)
                    if (is_emitted_agg(payload)) emit_type(payload);
            out << "typedef struct {\n    uint32_t l001_tag;\n    union {\n";
            for (const auto& variant : enumeration.variants) {
                out << "        struct {\n";
                if (variant.payload.empty()) out << "            uint8_t l001_empty;\n";
                for (size_t i = 0; i < variant.payload.size(); ++i)
                    out << "            " << c_type(variant.payload[i], program) << " l001_slot_" << i << ";\n";
                out << "        } l001_variant_" << variant.name << ";\n";
            }
            out << "    } l001_payload;\n} " << c_type(type, program) << ";\n";
        }
        emitted_types.insert(type);
    };
    for (const auto& record : program.records) emit_type(record.type);
    for (const auto& enumeration : program.enums) emit_type(enumeration.type);
    for (const auto& array : program.arrays) emit_type(array.type);
    for (const auto& map : program.maps) emit_type(map.type);
    for (const auto& layout : program.type_layouts) {
        std::string name = c_type(layout.type, program);
        out << "_Static_assert(sizeof(" << name << ") == " << layout.size
            << " && _Alignof(" << name << ") == " << layout.alignment
            << ", \"L001 target aggregate layout mismatch\");\n";
        if (layout.kind == MirLayoutKind::Record) {
            for (const auto& field : layout.fields)
                out << "_Static_assert(offsetof(" << name << ", " << field_name(field.name)
                    << ") == " << field.offset << ", \"L001 record field offset mismatch\");\n";
        } else if (layout.kind == MirLayoutKind::Array || layout.kind == MirLayoutKind::Map) {
            const char* label = layout.kind == MirLayoutKind::Array
                ? "\"L001 Array field offset mismatch\""
                : "\"L001 Map field offset mismatch\"";
            for (const auto& field : layout.fields)
                out << "_Static_assert(offsetof(" << name << ", " << field.name
                    << ") == " << field.offset << ", " << label << ");\n";
        } else {
            out << "_Static_assert(offsetof(" << name << ", l001_tag) == "
                << layout.tag_offset << " && offsetof(" << name << ", l001_payload) == "
                << layout.payload_offset << ", \"L001 enum tag/payload offset mismatch\");\n";
            for (const auto& variant : layout.variants) {
                out << "_Static_assert(sizeof(((" << name << " *)0)->l001_payload.l001_variant_"
                    << variant.name << ") == " << variant.size
                    << ", \"L001 enum variant size mismatch\");\n";
                for (size_t slot = 0; slot < variant.payload_offsets.size(); ++slot)
                    out << "_Static_assert(offsetof(" << name << ", l001_payload.l001_variant_"
                        << variant.name << ".l001_slot_" << slot << ") == "
                        << layout.payload_offset + variant.payload_offsets[slot]
                        << ", \"L001 enum payload offset mismatch\");\n";
            }
        }
    }
    auto is_owned_type = [&](TypeId type) {
        return type == text_type() || is_builtin_handle(type) ||
               arrays.contains(type) || maps.contains(type) ||
               (layouts.contains(type) && !layouts.at(type)->copy) ||
               (enum_layouts.contains(type) && !enum_layouts.at(type)->copy);
    };
    std::function<bool(TypeId)> is_cloneable_type = [&](TypeId type) -> bool {
        if (const auto* h = find_builtin_handle(type)) return h->cloneable;
        if (type == text_type()) return true;
        if (arrays.contains(type)) return is_cloneable_type(arrays.at(type)->element);
        if (maps.contains(type)) return is_cloneable_type(maps.at(type)->value);
        if (layouts.contains(type)) {
            for (const auto& field : layouts.at(type)->fields)
                if (!is_cloneable_type(field.type)) return false;
            return true;
        }
        if (enum_layouts.contains(type)) {
            for (const auto& variant : enum_layouts.at(type)->variants)
                for (TypeId payload : variant.payload)
                    if (!is_cloneable_type(payload)) return false;
            return true;
        }
        return true;
    };
    out << "static void " << drop_name(text_type()) << "(l001_text value) {\n"
           "#ifdef L001_TEST_DROP_TRACE\n"
           "    fputs(\"drop:\", stderr);\n"
           "    fwrite(value.data, 1, value.length, stderr);\n"
           "    fputc('\\n', stderr);\n"
           "#endif\n"
           "    l001_text_release(value);\n"
           "}\n";
    out << "static void " << drop_name(file_type()) << "(l001_file value) {\n"
           "    if (value.handle && !value.closed) {\n"
           "#ifdef L001_TEST_RESOURCE_TRACE\n"
           "        fprintf(stderr, \"resource_drop:file\\n\");\n"
           "#endif\n"
           "        if (value.writable) (void)fflush(value.handle);\n"
           "        (void)fclose(value.handle);\n"
           "    }\n"
           "}\n";
    std::set<TypeId> emitted_drops{text_type(), file_type()};
    if (uses_tensor) {
        out << "static void " << drop_name(tensor_type()) << "(l001_tensor value) {\n"
               "    l001_tensor_release(value.node);\n"
               "}\n";
        emitted_drops.insert(tensor_type());
    }
    if (uses_json) {
        out << "static void " << drop_name(json_type()) << "(l001_json value) {\n"
               "    l001_json_release_node(value.node);\n"
               "}\n";
        emitted_drops.insert(json_type());
    }
    if (uses_io_mock) {
        out << "static void " << drop_name(io_mock_type()) << "(l001_io_mock value) {\n"
               "    l001_io_mock_release(value.state);\n"
               "}\n";
        emitted_drops.insert(io_mock_type());
    }
    std::function<void(TypeId)> emit_drop = [&](TypeId type) {
        if (emitted_drops.contains(type)) return;
        if (arrays.contains(type)) {
            TypeId elem = arrays.at(type)->element;
            if (is_owned_type(elem)) emit_drop(elem);
            out << "static void " << drop_name(type) << "(" << c_type(type, program) << " value) {\n";
            if (is_owned_type(elem)) {
                out << "    for (size_t i = value.length; i > 0; --i) {\n"
                    << "        " << drop_name(elem) << "(value.data[i - 1]);\n"
                    << "    }\n";
            }
            out << "#ifdef L001_TEST_ARRAY_ALLOC_TRACE\n"
                   "    if (value.data) fprintf(stderr, \"array_free:%zu\\n\", value.capacity);\n"
                   "#endif\n"
                   "    free(value.data);\n}\n";
            emitted_drops.insert(type);
            return;
        }
        if (maps.contains(type)) {
            const auto& map = *maps.at(type);
            if (is_owned_type(map.key)) emit_drop(map.key);
            if (is_owned_type(map.value)) emit_drop(map.value);
            out << "static void " << drop_name(type) << "(" << c_type(type, program) << " value) {\n";
            if (is_owned_type(map.key) || is_owned_type(map.value)) {
                out << "    for (size_t i = value.length; i > 0; --i) {\n";
                if (is_owned_type(map.value))
                    out << "        " << drop_name(map.value) << "(value.values[i - 1]);\n";
                if (is_owned_type(map.key))
                    out << "        " << drop_name(map.key) << "(value.keys[i - 1]);\n";
                out << "    }\n";
            }
            out << "    free(value.keys);\n"
                   "    free(value.values);\n"
                   "    free(value.buckets);\n}\n";
            emitted_drops.insert(type);
            return;
        }
        if (enum_layouts.contains(type)) {
            const auto& enumeration = *enum_layouts.at(type);
            for (const auto& variant : enumeration.variants)
                for (TypeId payload : variant.payload)
                    if (is_owned_type(payload)) emit_drop(payload);
            out << "static void " << drop_name(type) << "(" << c_type(type, program)
                << " value) {\n    switch (value.l001_tag) {\n";
            for (size_t tag = 0; tag < enumeration.variants.size(); ++tag) {
                const auto& variant = enumeration.variants[tag];
                out << "    case " << tag << "U:\n";
                for (size_t slot = variant.payload.size(); slot > 0; --slot) {
                    TypeId payload = variant.payload[slot - 1];
                    if (is_owned_type(payload))
                        out << "        " << drop_name(payload) << "(value.l001_payload.l001_variant_"
                            << variant.name << ".l001_slot_" << slot - 1 << ");\n";
                }
                out << "        break;\n";
            }
            out << "    default: l001_trap(0);\n    }\n}\n";
            emitted_drops.insert(type);
            return;
        }
        auto found = layouts.find(type);
        if (found == layouts.end()) throw std::logic_error("owned destructor type is unsupported");
        const auto& record = *found->second;
        for (const auto& field : record.fields)
            if (is_owned_type(field.type)) emit_drop(field.type);
        out << "static void " << drop_name(type) << "(" << c_type(type, program) << " value) {\n";
        for (auto it = record.fields.rbegin(); it != record.fields.rend(); ++it)
            if (is_owned_type(it->type))
                out << "    " << drop_name(it->type) << "(value." << field_name(it->name) << ");\n";
        out << "}\n";
        emitted_drops.insert(type);
    };
    for (const auto& record : program.records) if (!record.copy) emit_drop(record.type);
    for (const auto& enumeration : program.enums) if (!enumeration.copy) emit_drop(enumeration.type);
    for (const auto& array : program.arrays) emit_drop(array.type);
    for (const auto& map : program.maps) emit_drop(map.type);

    for (const auto& array : program.arrays) {
        std::string name = c_type(array.type, program);
        std::string element = c_type(array.element, program);
        out << "static " << name << " " << name << "_new(size_t length, int line) {\n"
               "    " << name << " result = {NULL, 0, 0};\n"
               "    result.data = (" << element << " *)l001_array_grow(NULL, 0, &result.capacity, length, sizeof(" << element << "), line);\n"
               "    result.length = length;\n"
               "    return result;\n}\n";
    }
    out << "static l001_text " << clone_name(text_type()) << "(const l001_text *source, int line) {\n"
           "    return l001_text_clone(source, line);\n}\n";
    std::set<TypeId> emitted_clones{text_type()};
    if (uses_json) {
        out << "static l001_json " << clone_name(json_type()) << "(const l001_json *source, int line) {\n"
               "    return (l001_json){l001_json_clone_node(source->node, line)};\n}\n";
        emitted_clones.insert(json_type());
    }
    std::function<void(TypeId)> emit_clone = [&](TypeId type) {
        if (emitted_clones.contains(type)) return;
        if (arrays.contains(type)) {
            TypeId elem = arrays.at(type)->element;
            if (is_owned_type(elem)) emit_clone(elem);
            std::string name = c_type(type, program);
            std::string element = c_type(elem, program);
            out << "static " << name << " " << clone_name(type) << "(const " << name << " *source, int line) {\n"
                << "    " << name << " result = " << name << "_new(source->length, line);\n";
            if (is_owned_type(elem)) {
                out << "    for (size_t i = 0; i < source->length; ++i) {\n"
                    << "        result.data[i] = " << clone_name(elem) << "(&source->data[i], line);\n"
                    << "    }\n";
            } else {
                out << "    if (source->length) memcpy(result.data, source->data, source->length * sizeof(" << element << "));\n";
            }
            out << "    return result;\n}\n";
            emitted_clones.insert(type);
            return;
        }
        if (maps.contains(type)) {
            const auto& map = *maps.at(type);
            if (is_owned_type(map.key)) emit_clone(map.key);
            if (is_owned_type(map.value)) emit_clone(map.value);
            std::string name = c_type(type, program);
            std::string key_c = c_type(map.key, program);
            std::string val_c = c_type(map.value, program);
            out << "static " << name << " " << clone_name(type) << "(const " << name << " *source, int line) {\n"
                << "    (void)line;\n"
                << "    " << name << " result = {NULL, NULL, 0, 0, NULL, 0, 0};\n"
                << "    if (source->length == 0) return result;\n"
                << "    result.keys = (" << key_c << " *)malloc(source->capacity * sizeof(" << key_c << "));\n"
                << "    result.values = (" << val_c << " *)malloc(source->capacity * sizeof(" << val_c << "));\n"
                << "    result.buckets = (size_t *)malloc(source->bucket_capacity * sizeof(size_t));\n"
                << "    if (!result.keys || !result.values || !result.buckets) {\n"
                << "        free(result.keys); free(result.values); free(result.buckets);\n"
                << "        l001_map_resource_trap(line, \"out of memory\");\n"
                << "    }\n"
                << "    result.capacity = source->capacity;\n"
                << "    result.bucket_capacity = source->bucket_capacity;\n"
                << "    result.bucket_used = source->bucket_used;\n"
                << "    memcpy(result.buckets, source->buckets, source->bucket_capacity * sizeof(size_t));\n";
            if (is_owned_type(map.key)) {
                out << "    for (size_t i = 0; i < source->length; ++i)\n"
                    << "        result.keys[i] = " << clone_name(map.key) << "(&source->keys[i], line);\n";
            } else {
                out << "    memcpy(result.keys, source->keys, source->length * sizeof(" << key_c << "));\n";
            }
            if (is_owned_type(map.value)) {
                out << "    for (size_t i = 0; i < source->length; ++i)\n"
                    << "        result.values[i] = " << clone_name(map.value) << "(&source->values[i], line);\n";
            } else {
                out << "    memcpy(result.values, source->values, source->length * sizeof(" << val_c << "));\n";
            }
            out << "    result.length = source->length;\n"
                << "    return result;\n}\n";
            emitted_clones.insert(type);
            return;
        }
        if (enum_layouts.contains(type)) {
            const auto& enumeration = *enum_layouts.at(type);
            for (const auto& variant : enumeration.variants)
                for (TypeId payload : variant.payload)
                    if (is_owned_type(payload)) emit_clone(payload);
            std::string name = c_type(type, program);
            out << "static " << name << " " << clone_name(type) << "(const " << name << " *source, int line) {\n"
                << "    " << name << " result = *source;\n"
                << "    switch (source->l001_tag) {\n";
            for (size_t tag = 0; tag < enumeration.variants.size(); ++tag) {
                const auto& variant = enumeration.variants[tag];
                out << "    case " << tag << "U:\n";
                for (size_t slot = 0; slot < variant.payload.size(); ++slot) {
                    TypeId payload = variant.payload[slot];
                    if (is_owned_type(payload))
                        out << "        result.l001_payload.l001_variant_" << variant.name
                            << ".l001_slot_" << slot << " = " << clone_name(payload)
                            << "(&source->l001_payload.l001_variant_" << variant.name
                            << ".l001_slot_" << slot << ", line);\n";
                }
                out << "        break;\n";
            }
            out << "    default: l001_trap(line);\n    }\n    return result;\n}\n";
            emitted_clones.insert(type);
            return;
        }
        auto found = layouts.find(type);
        if (found == layouts.end()) throw std::logic_error("owned clone type is unsupported");
        const auto& record = *found->second;
        for (const auto& field : record.fields)
            if (is_owned_type(field.type)) emit_clone(field.type);
        std::string name = c_type(type, program);
        out << "static " << name << " " << clone_name(type) << "(const " << name << " *source, int line) {\n"
            << "    " << name << " result = *source;\n";
        for (const auto& field : record.fields)
            if (is_owned_type(field.type))
                out << "    result." << field_name(field.name) << " = " << clone_name(field.type)
                    << "(&source->" << field_name(field.name) << ", line);\n";
        out << "    return result;\n}\n";
        emitted_clones.insert(type);
    };
    for (const auto& array : program.arrays)
        if (is_cloneable_type(array.element)) emit_clone(array.type);
    for (const auto& map : program.maps)
        if (is_cloneable_type(map.value)) emit_clone(map.type);

    for (const auto& array : program.arrays) {
        std::string name = c_type(array.type, program);
        std::string element = c_type(array.element, program);
        bool owned_elem = is_owned_type(array.element);
        if (is_cloneable_type(array.element)) {
            out << "static " << name << " " << name << "_clone(const " << name << " *source, int line) {\n"
                   "    return " << clone_name(array.type) << "(source, line);\n}\n";
        }
        if (!owned_elem) {
            out << "static " << element << " " << name << "_get(const " << name << " *source, size_t index, int line) {\n"
                   "    if (index >= source->length) l001_trap(line);\n"
                   "    return source->data[index];\n}\n";
        }
        out << "static " << element << " *" << name << "_ref(const " << name << " *source, size_t index, int line) {\n"
               "    if (index >= source->length) l001_trap(line);\n"
               "    return &source->data[index];\n}\n";
        out << "static " << element << " *" << name << "_ref_mut(" << name << " *source, size_t index, int line) {\n"
               "    if (index >= source->length) l001_trap(line);\n"
               "    return &source->data[index];\n}\n";
        out << "static void " << name << "_set(" << name << " *source, size_t index, "
            << element << " value, int line) {\n"
               "    if (index >= source->length) l001_trap(line);\n";
        if (owned_elem) {
            out << "    " << element << " l001_old = source->data[index];\n"
                   "    source->data[index] = value;\n"
                   "    " << drop_name(array.element) << "(l001_old);\n}\n";
        } else {
            out << "    source->data[index] = value;\n}\n";
        }
        out << "static void " << name << "_reserve(" << name << " *source, size_t additional, int line) {\n"
               "    source->data = (" << element << " *)l001_array_grow(source->data, source->length, &source->capacity, additional, sizeof(" << element << "), line);\n"
               "}\n";
        out << "static void " << name << "_push(" << name << " *source, " << element << " value, int line) {\n"
               "    " << name << "_reserve(source, 1, line);\n"
               "    source->data[source->length++] = value;\n}\n";
        if (is_cloneable_type(array.element)) {
            out << "static void " << name << "_extend(" << name << " *dst, const " << name << " *src, int line) {\n"
                   "    if (src->length == 0) return;\n"
                   "    " << name << "_reserve(dst, src->length, line);\n";
            if (owned_elem) {
                out << "    for (size_t i = 0; i < src->length; ++i)\n"
                       "        dst->data[dst->length + i] = " << clone_name(array.element) << "(&src->data[i], line);\n";
            } else {
                out << "    memcpy(dst->data + dst->length, src->data, src->length * sizeof(" << element << "));\n";
            }
            out << "    dst->length += src->length;\n}\n";
        }
        std::string option = c_type(SemanticModel::intern_type("Option<" + array.name.substr(6)), program);
        out << "static " << option << " " << name << "_pop(" << name << " *source) {\n"
               "    " << option << " result = {0};\n"
               "    if (source->length == 0) { result.l001_tag = 1U; return result; }\n"
               "    result.l001_tag = 0U;\n"
               "    result.l001_payload.l001_variant_Some.l001_slot_0 = source->data[--source->length];\n"
               "    return result;\n}\n";
        if (array.element == scalar_id(ScalarType::I64) ||
            array.element == scalar_id(ScalarType::U64)) {
            out << "static void " << name << "_sift(" << element
                << " *data, size_t root, size_t count) {\n"
                   "    while (count >= 2 && root <= (count - 2) / 2) {\n"
                   "        size_t child = root * 2 + 1;\n"
                   "        if (child + 1 < count && data[child] < data[child + 1]) ++child;\n"
                   "        if (data[root] >= data[child]) break;\n"
                   "        " << element << " swap = data[root];\n"
                   "        data[root] = data[child]; data[child] = swap;\n"
                   "        root = child;\n"
                   "    }\n}\n";
            out << "static void " << name << "_sort(" << name << " *source) {\n"
                   "    size_t count = source->length;\n"
                   "    if (count < 2) return;\n"
                   "    for (size_t start = count / 2; start > 0; ) {\n"
                   "        --start; " << name << "_sift(source->data, start, count);\n"
                   "    }\n"
                   "    for (size_t end = count; end > 1; ) {\n"
                   "        --end;\n"
                   "        " << element << " swap = source->data[0];\n"
                   "        source->data[0] = source->data[end]; source->data[end] = swap;\n"
                   "        " << name << "_sift(source->data, 0, end);\n"
                   "    }\n}\n";
        }
    }
    for (const auto& map : program.maps) {
        std::string name = c_type(map.type, program);
        std::string key_c = c_type(map.key, program);
        std::string val_c = c_type(map.value, program);
        bool text_key = map.key == text_type();
        bool owned_val = is_owned_type(map.value);
        bool cloneable_val = is_cloneable_type(map.value);
        std::string lkey_param = text_key ? "const l001_text *" : (key_c + " ");
        // Split "Map<K,V>" for Option<V> and Array<K>
        std::string inner = map.name.substr(4, map.name.size() - 5);
        size_t comma = 0;
        int angle = 0;
        for (size_t idx = 0; idx < inner.size(); ++idx) {
            if (inner[idx] == '<') ++angle;
            else if (inner[idx] == '>') --angle;
            else if (inner[idx] == ',' && angle == 0) { comma = idx; break; }
        }
        std::string key_str = inner.substr(0, comma);
        std::string val_str = inner.substr(comma + 1);
        TypeId opt_val_id = SemanticModel::intern_type("Option<" + val_str + ">");
        TypeId keys_arr_id = SemanticModel::intern_type("Array<" + key_str + ">");
        std::string opt_val_c = enum_layouts.contains(opt_val_id) ? c_type(opt_val_id, program) : "";
        std::string keys_arr_c = arrays.contains(keys_arr_id) ? c_type(keys_arr_id, program) : "";

        if (text_key) {
            out << "static uint64_t " << name << "_hash_key(const l001_text *key) {\n"
                   "    return l001_hash_bytes(key->data, key->length);\n}\n"
                   "static int " << name << "_eq_key(const l001_text *a, const l001_text *b) {\n"
                   "    return a->length == b->length && (a->length == 0 || memcmp(a->data, b->data, a->length) == 0);\n}\n";
        } else {
            out << "static uint64_t " << name << "_hash_key(" << key_c << " key) {\n"
                   "    return l001_hash_u64((uint64_t)key);\n}\n"
                   "static int " << name << "_eq_key(" << key_c << " a, " << key_c << " b) {\n"
                   "    return a == b;\n}\n";
        }
        std::string stored_key_arg = text_key ? "&source->keys[idx]" : "source->keys[idx]";
        std::string stored_key_i = text_key ? "&source->keys[i]" : "source->keys[i]";
        out << "static size_t " << name << "_find(const " << name << " *source, " << lkey_param << "key) {\n"
               "    if (source->length == 0 || source->bucket_capacity == 0) return SIZE_MAX;\n"
               "    size_t mask = source->bucket_capacity - 1;\n"
               "    size_t pos = (size_t)(" << name << "_hash_key(key)) & mask;\n"
               "    for (size_t step = 0; step < source->bucket_capacity; ++step) {\n"
               "        size_t slot = source->buckets[pos];\n"
               "        if (slot == 0) return SIZE_MAX;\n"
               "        if (slot != SIZE_MAX) {\n"
               "            size_t idx = slot - 1;\n"
               "            if (" << name << "_eq_key(" << stored_key_arg << ", key)) return idx;\n"
               "        }\n"
               "        pos = (pos + 1) & mask;\n"
               "    }\n"
               "    return SIZE_MAX;\n}\n";
        out << "static void " << name << "_rehash(" << name << " *source, int line) {\n"
               "    size_t max_bcap = SIZE_MAX / sizeof(size_t);\n"
               "    size_t next = 8;\n"
               "    while ((source->length + 1) > (next / 10) * 7 + ((next % 10) * 7) / 10) {\n"
               "        if (next > max_bcap / 2) l001_map_resource_trap(line, \"capacity overflow\");\n"
               "        next *= 2;\n"
               "    }\n"
               "    size_t *nb = (size_t *)calloc(next, sizeof(size_t));\n"
               "    if (!nb) l001_map_resource_trap(line, \"out of memory\");\n"
               "    size_t mask = next - 1;\n"
               "    for (size_t i = 0; i < source->length; ++i) {\n"
               "        size_t pos = (size_t)(" << name << "_hash_key(" << stored_key_i << ")) & mask;\n"
               "        while (nb[pos] != 0) pos = (pos + 1) & mask;\n"
               "        nb[pos] = i + 1;\n"
               "    }\n"
               "    free(source->buckets);\n"
               "    source->buckets = nb;\n"
               "    source->bucket_capacity = next;\n"
               "    source->bucket_used = source->length;\n}\n";
        if (!opt_val_c.empty()) {
            std::string lookup_incoming = text_key ? "&key" : "key";
            out << "static " << opt_val_c << " " << name << "_insert(" << name << " *source, "
                << key_c << " key, " << val_c << " value, int line) {\n"
                << "    " << opt_val_c << " result = {0};\n"
                << "    size_t existing = " << name << "_find(source, " << lookup_incoming << ");\n"
                << "    if (existing != SIZE_MAX) {\n"
                << "        result.l001_tag = 0U;\n"
                << "        result.l001_payload.l001_variant_Some.l001_slot_0 = source->values[existing];\n"
                << "        source->values[existing] = value;\n";
            if (text_key) out << "        " << drop_name(map.key) << "(key);\n";
            out << "        return result;\n"
                << "    }\n"
                << "    if (source->length >= SIZE_MAX - 2) l001_map_resource_trap(line, \"capacity overflow\");\n"
                << "    if (source->length == source->capacity) {\n"
                << "        size_t max_k = SIZE_MAX / sizeof(" << key_c << ");\n"
                << "        size_t max_v = SIZE_MAX / sizeof(" << val_c << ");\n"
                << "        size_t max_cap = max_k < max_v ? max_k : max_v;\n"
                << "        if (source->length >= max_cap) l001_map_resource_trap(line, \"capacity overflow\");\n"
                << "        size_t next = source->capacity ? (source->capacity > max_cap / 2 ? max_cap : source->capacity * 2) : 4;\n"
                << "        if (next < source->length + 1) next = source->length + 1;\n"
                << "        " << key_c << " *nk = (" << key_c << " *)realloc(source->keys, next * sizeof(" << key_c << "));\n"
                << "        if (!nk) l001_map_resource_trap(line, \"out of memory\");\n"
                << "        source->keys = nk;\n"
                << "        " << val_c << " *nv = (" << val_c << " *)realloc(source->values, next * sizeof(" << val_c << "));\n"
                << "        if (!nv) l001_map_resource_trap(line, \"out of memory\");\n"
                << "        source->values = nv;\n"
                << "        source->capacity = next;\n"
                << "    }\n"
                << "    if (source->bucket_capacity == 0 || (source->bucket_used + 1) > (source->bucket_capacity / 10) * 7 + ((source->bucket_capacity % 10) * 7) / 10)\n"
                << "        " << name << "_rehash(source, line);\n"
                << "    size_t mask = source->bucket_capacity - 1;\n"
                << "    size_t pos = (size_t)(" << name << "_hash_key(" << lookup_incoming << ")) & mask;\n"
                << "    size_t tombstone = SIZE_MAX;\n"
                << "    for (size_t step = 0; step < source->bucket_capacity; ++step) {\n"
                << "        size_t slot = source->buckets[pos];\n"
                << "        if (slot == 0) {\n"
                << "            size_t target = tombstone != SIZE_MAX ? tombstone : pos;\n"
                << "            if (tombstone == SIZE_MAX) source->bucket_used++;\n"
                << "            source->keys[source->length] = key;\n"
                << "            source->values[source->length] = value;\n"
                << "            source->buckets[target] = source->length + 1;\n"
                << "            source->length++;\n"
                << "            result.l001_tag = 1U;\n"
                << "            return result;\n"
                << "        }\n"
                << "        if (slot == SIZE_MAX && tombstone == SIZE_MAX) tombstone = pos;\n"
                << "        pos = (pos + 1) & mask;\n"
                << "    }\n"
                << "    l001_map_resource_trap(line, \"probe table exhausted\");\n}\n";
            if (cloneable_val) {
                out << "static " << opt_val_c << " " << name << "_get(const " << name << " *source, "
                    << lkey_param << "key, int line) {\n"
                    << "    (void)line;\n"
                    << "    " << opt_val_c << " result = {0};\n"
                    << "    size_t idx = " << name << "_find(source, key);\n"
                    << "    if (idx == SIZE_MAX) { result.l001_tag = 1U; return result; }\n"
                    << "    result.l001_tag = 0U;\n";
                if (owned_val)
                    out << "    result.l001_payload.l001_variant_Some.l001_slot_0 = "
                        << clone_name(map.value) << "(&source->values[idx], line);\n";
                else
                    out << "    result.l001_payload.l001_variant_Some.l001_slot_0 = source->values[idx];\n";
                out << "    return result;\n}\n";
            }
            out << "static " << opt_val_c << " " << name << "_remove(" << name << " *source, "
                << lkey_param << "key) {\n"
                << "    " << opt_val_c << " result = {0};\n"
                << "    if (source->length == 0 || source->bucket_capacity == 0) { result.l001_tag = 1U; return result; }\n"
                << "    size_t mask = source->bucket_capacity - 1;\n"
                << "    size_t pos = (size_t)(" << name << "_hash_key(key)) & mask;\n"
                << "    for (size_t step = 0; step < source->bucket_capacity; ++step) {\n"
                << "        size_t slot = source->buckets[pos];\n"
                << "        if (slot == 0) { result.l001_tag = 1U; return result; }\n"
                << "        if (slot != SIZE_MAX) {\n"
                << "            size_t idx = slot - 1;\n"
                << "            if (" << name << "_eq_key(" << stored_key_arg << ", key)) {\n"
                << "                source->buckets[pos] = SIZE_MAX;\n"
                << "                result.l001_tag = 0U;\n"
                << "                result.l001_payload.l001_variant_Some.l001_slot_0 = source->values[idx];\n";
            if (text_key) out << "                " << drop_name(map.key) << "(source->keys[idx]);\n";
            out << "                size_t tail = source->length - 1 - idx;\n"
                << "                if (tail > 0) {\n"
                << "                    memmove(&source->keys[idx], &source->keys[idx + 1], tail * sizeof(" << key_c << "));\n"
                << "                    memmove(&source->values[idx], &source->values[idx + 1], tail * sizeof(" << val_c << "));\n"
                << "                }\n"
                << "                source->length--;\n"
                << "                for (size_t b = 0; b < source->bucket_capacity; ++b) {\n"
                << "                    size_t s = source->buckets[b];\n"
                << "                    if (s != 0 && s != SIZE_MAX && s > idx + 1) source->buckets[b] = s - 1;\n"
                << "                }\n"
                << "                return result;\n"
                << "            }\n"
                << "        }\n"
                << "        pos = (pos + 1) & mask;\n"
                << "    }\n"
                << "    result.l001_tag = 1U;\n"
                << "    return result;\n}\n";
        }
        if (!keys_arr_c.empty()) {
            out << "static " << keys_arr_c << " " << name << "_keys(const " << name << " *source, int line) {\n"
                << "    " << keys_arr_c << " result = " << keys_arr_c << "_new(source->length, line);\n";
            if (text_key) {
                out << "    for (size_t i = 0; i < source->length; ++i)\n"
                    << "        result.data[i] = " << clone_name(map.key) << "(&source->keys[i], line);\n";
            } else {
                out << "    if (source->length) memcpy(result.data, source->keys, source->length * sizeof(" << key_c << "));\n";
            }
            out << "    return result;\n}\n";
        }
        out << "static void " << name << "_clear(" << name << " *source) {\n";
        if (text_key || owned_val) {
            out << "    for (size_t i = source->length; i > 0; --i) {\n";
            if (owned_val) out << "        " << drop_name(map.value) << "(source->values[i - 1]);\n";
            if (text_key) out << "        " << drop_name(map.key) << "(source->keys[i - 1]);\n";
            out << "    }\n";
        }
        out << "    source->length = 0;\n"
               "    source->bucket_used = 0;\n"
               "    if (source->buckets && source->bucket_capacity)\n"
               "        memset(source->buckets, 0, source->bucket_capacity * sizeof(size_t));\n}\n";
        if (cloneable_val) {
            out << "static " << name << " " << name << "_clone(const " << name << " *source, int line) {\n"
                   "    return " << clone_name(map.type) << "(source, line);\n}\n";
        }
    }
    MirCEmission sections;
    sections.runtime_header = out.str();
    auto ffi_slice_type = [&](TypeId type) -> std::optional<std::string> {
        for (const auto& borrow : program.borrow_types) {
            if (borrow.type != type) continue;
            auto found = arrays.find(borrow.base);
            if (found == arrays.end()) return std::nullopt;
            auto scalar = scalar_from_id(found->second->element);
            if (!scalar || *scalar == ScalarType::Unit) return std::nullopt;
            std::string tag(scalar_name(*scalar));
            for (char& c : tag) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            return std::string(borrow.mutable_borrow ? "l001_slice_mut_" : "l001_slice_const_") + tag;
        }
        return std::nullopt;
    };
    auto signature = [&](std::ostream& stream, const MirFunction& function) {
        if (!external_linkage && !function.external) stream << "static ";
        if (function.external && function.result_type == scalar_id(ScalarType::Unit)) stream << "void";
        else stream << c_type(function.result_type, program);
        stream << " " << (function.external ? function.name : function_name(function.name)) << "(";
        if (function.parameters.empty()) stream << "void";
        for (size_t i = 0; i < function.parameters.size(); ++i) {
            if (i) stream << ", ";
            std::string param_c = c_type(function.parameters[i].type, program);
            if (function.external) {
                if (auto slice = ffi_slice_type(function.parameters[i].type)) param_c = *slice;
            }
            stream << param_c << " " << parameter_name(function.parameters[i].name);
        }
        stream << ")";
    };
    out.str({});
    out.clear();
    for (const auto& function : program.functions) {
        if (function.is_test && entry_mode != CEntryMode::TestRunner) continue;
        signature(out, function); out << ";\n";
    }
    sections.prototypes = out.str();
    for (const auto& function : program.functions) {
        if (function.external) continue;
        if (function.is_test && entry_mode != CEntryMode::TestRunner) continue;
        std::ostringstream body;
        std::ostream& out = body;
        signature(out, function); out << " {\n";
        std::map<ValueId, TypeId> values;
        for (const auto& block : function.blocks) {
            for (const auto& parameter : block.parameters) values.emplace(parameter.value, parameter.type);
            for (const auto& op : block.operations)
                if (op.result.value) values.emplace(op.result, op.type);
        }
        for (const auto& [id, type] : values)
            out << "    " << c_type(type, program) << " " << value_name(id) << ";\n";
        std::map<SymbolId, TypeId> owner_types;
        for (const auto& owner : function.owners) {
            owner_types.emplace(owner.symbol, owner.type);
            out << "    uint8_t " << live_name(owner.symbol) << " = "
                << (owner.parameter ? "1" : "0") << ";\n";
        }
        out << "    goto " << block_name(function.entry) << ";\n";
        auto edge_assignments = [&](BlockId target, const std::vector<ValueId>& arguments) {
            const MirBlock* destination = nullptr;
            for (const auto& candidate : function.blocks)
                if (candidate.id == target) { destination = &candidate; break; }
            out << "        {\n";
            for (size_t i = 0; i < arguments.size(); ++i)
                out << "            " << c_type(destination->parameters[i].type, program) << " l001_edge_arg_" << i
                    << " = " << value_name(arguments[i]) << ";\n";
            for (size_t i = 0; i < arguments.size(); ++i)
                out << "            " << value_name(destination->parameters[i].value) << " = l001_edge_arg_"
                    << i << ";\n";
            out << "            goto " << block_name(target) << ";\n";
            out << "        }\n";
        };
        for (const auto& block : function.blocks) {
            out << block_name(block.id) << ":\n";
            for (const auto& op : block.operations) {
                int line = source_line ? source_line(op.origin.span) :
                    static_cast<int>(source.line_column(op.origin.span.start).line);
                std::string result = value_name(op.result);
                if (op.kind == MirOpKind::Constant) {
                    if (op.type == text_type())
                        out << "    " << result << " = (l001_text){(const unsigned char*)"
                            << bytes_c(op.text_bytes) << ", " << op.text_bytes.size() << ", NULL};\n";
                    else out << "    " << result << " = " << constant_c(op) << ";\n";
                } else if (op.kind == MirOpKind::ParameterLoad) {
                    out << "    " << result << " = " << parameter_name(function.parameters[op.parameter_index].name) << ";\n";
                } else if (op.kind == MirOpKind::Copy || op.kind == MirOpKind::Move) {
                    out << "    " << result << " = " << value_name(op.inputs[0]) << ";\n";
                    if (op.kind == MirOpKind::Move && op.owner.value)
                        out << "    " << live_name(op.owner) << " = 0;\n";
                } else if (op.kind == MirOpKind::Own) {
                    out << "    " << live_name(op.owner) << " = 1;\n";
                    out << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::Assert) {
                    out << "    if (!" << value_name(op.inputs[0]) << ") l001_panic(" << line
                        << ", " << value_name(op.inputs[1]) << "->data, "
                        << value_name(op.inputs[1]) << "->length);\n"
                        << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::Drop) {
                    out << "    if (" << live_name(op.owner) << ") {\n"
                        << "        " << drop_name(owner_types.at(op.owner)) << "("
                        << value_name(op.inputs[0]) << ");\n"
                        << "        " << live_name(op.owner) << " = 0;\n"
                        << "    }\n";
                    out << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::DropValue) {
                    out << "    " << drop_name(values.at(op.inputs[0])) << "("
                        << value_name(op.inputs[0]) << ");\n";
                    out << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::Borrow) {
                    bool from_pointer = false;
                    for (const auto& borrow : program.borrow_types)
                        if (borrow.type == values.at(op.inputs[0])) from_pointer = true;
                    out << "    " << result << " = " << (from_pointer ? "" : "&")
                        << value_name(op.inputs[0]) << ";\n";
                } else if (op.kind == MirOpKind::Deref) {
                    out << "    " << result << " = *" << value_name(op.inputs[0]) << ";\n";
                } else if (op.kind == MirOpKind::StoreRef) {
                    out << "    *" << value_name(op.inputs[0]) << " = " << value_name(op.inputs[1]) << ";\n";
                    out << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::FieldBorrow) {
                    out << "    " << result << " = &" << value_name(op.inputs[0]) << "->"
                        << field_name(op.field_name) << ";\n";
                } else if (op.kind == MirOpKind::IndexBorrow) {
                    TypeId borrowed = values.at(op.inputs[0]);
                    TypeId array{};
                    bool is_mut = false;
                    for (const auto& item : program.borrow_types)
                        if (item.type == borrowed) { array = item.base; break; }
                    for (const auto& item : program.borrow_types)
                        if (item.type == op.type) { is_mut = item.mutable_borrow; break; }
                    out << "    " << result << " = " << c_type(array, program)
                        << (is_mut ? "_ref_mut(" : "_ref(")
                        << value_name(op.inputs[0]) << ", " << value_name(op.inputs[1])
                        << ", " << line << ");\n";
                } else if (op.kind == MirOpKind::RecordConstruct) {
                    if (op.inputs.empty()) out << "    " << result << ".l001_empty = 0;\n";
                    for (size_t i = 0; i < op.inputs.size(); ++i)
                        out << "    " << result << "." << field_name(op.field_names[i]) << " = "
                            << value_name(op.inputs[i]) << ";\n";
                } else if (op.kind == MirOpKind::RecordField) {
                    out << "    " << result << " = " << value_name(op.inputs[0]) << "."
                        << field_name(op.field_name) << ";\n";
                } else if (op.kind == MirOpKind::EnumConstruct) {
                    const auto& variants = enum_layouts.at(op.type)->variants;
                    size_t tag = 0;
                    while (variants[tag].name != op.field_name) ++tag;
                    out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n";
                    out << "    " << result << ".l001_tag = " << tag << "U;\n";
                    for (size_t i = 0; i < op.inputs.size(); ++i)
                        out << "    " << result << ".l001_payload.l001_variant_" << op.field_name
                            << ".l001_slot_" << i << " = " << value_name(op.inputs[i]) << ";\n";
                } else if (op.kind == MirOpKind::EnumTag) {
                    out << "    if (" << value_name(op.inputs[0]) << ".l001_tag >= "
                        << enum_layouts.at(values.at(op.inputs[0]))->variants.size()
                        << "U) l001_trap(" << line << ");\n";
                    out << "    " << result << " = " << value_name(op.inputs[0]) << ".l001_tag;\n";
                } else if (op.kind == MirOpKind::EnumPayload) {
                    const auto& variants = enum_layouts.at(values.at(op.inputs[0]))->variants;
                    size_t tag = 0;
                    while (variants[tag].name != op.field_name) ++tag;
                    out << "    if (" << value_name(op.inputs[0]) << ".l001_tag != " << tag
                        << "U) l001_trap(" << line << ");\n";
                    out << "    " << result << " = " << value_name(op.inputs[0])
                        << ".l001_payload.l001_variant_" << op.field_name
                        << ".l001_slot_" << op.parameter_index << ";\n";
                } else if (op.kind == MirOpKind::Check) {
                    if (op.arithmetic_op == "convert") {
                        auto source_type = *scalar_from_id(values.at(op.inputs[0]));
                        auto target_type = *scalar_from_id(op.type);
                        std::string value = value_name(op.inputs[0]);
                        std::string upper = bound_c(target_type, false);
                        std::string condition;
                        if (floating_type(source_type)) {
                            unsigned width = integer_width(target_type);
                            unsigned exponent = signed_integer_type(target_type) ? width - 1 : width;
                            std::string high = "0x1p" + std::to_string(exponent) + "L";
                            std::string low = signed_integer_type(target_type) ? "-" + high : "0.0L";
                            condition = "!isfinite(" + value + ") || (long double)" + value +
                                        " < " + low + " || (long double)" + value + " >= " + high;
                        } else if (signed_integer_type(source_type)) {
                            if (signed_integer_type(target_type))
                                condition = "(int64_t)" + value + " < (int64_t)" + bound_c(target_type, true) +
                                            " || (int64_t)" + value + " > (int64_t)" + upper;
                            else condition = value + " < 0 || (uint64_t)" + value + " > (uint64_t)" + upper;
                        } else condition = "(uint64_t)" + value + " > (uint64_t)" + upper;
                        out << "    if (" << condition << ") l001_trap(" << line << ");\n";
                    } else if (op.arithmetic_op == "<<" || op.arithmetic_op == ">>") {
                        out << "    l001_shift_" << suffix(op.type) << "(" << value_name(op.inputs[1])
                            << ", " << line << ");\n";
                    } else {
                        std::string helper = op.inputs.size() == 1 ? "neg" : std::string(binary_helper(op.arithmetic_op));
                        out << "    (void)l001_" << helper << "_" << suffix(op.type) << "(";
                        for (ValueId input : op.inputs) out << value_name(input) << ", ";
                        out << line << ");\n";
                    }
                } else if (op.kind == MirOpKind::Unary) {
                    out << "    " << result << " = " << op.arithmetic_op << value_name(op.inputs[0]) << ";\n";
                } else if (op.kind == MirOpKind::Binary) {
                    out << "    " << result << " = " << value_name(op.inputs[0]) << " " << op.arithmetic_op
                        << " " << value_name(op.inputs[1]) << ";\n";
                } else if (op.kind == MirOpKind::Compare) {
                    out << "    " << result << " = " << value_name(op.inputs[0]) << " " << op.arithmetic_op
                        << " " << value_name(op.inputs[1]) << ";\n";
                } else if (op.kind == MirOpKind::Call) {
                    const auto& callee = *names.at(op.callee);
                    bool void_call = callee.external && callee.result_type == scalar_id(ScalarType::Unit);
                    out << "    ";
                    if (!void_call) out << result << " = ";
                    out << (callee.external ? callee.name : function_name(callee.name)) << "(";
                    for (size_t i = 0; i < op.inputs.size(); ++i) {
                        if (i) out << ", ";
                        if (callee.external) {
                            if (auto slice = ffi_slice_type(callee.parameters[i].type)) {
                                out << "((" << *slice << "){ " << value_name(op.inputs[i])
                                    << "->data, " << value_name(op.inputs[i]) << "->length })";
                                continue;
                            }
                        }
                        out << value_name(op.inputs[i]);
                    }
                    out << ");\n";
                    if (void_call) out << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::Wrap) {
                    out << "    " << result << " = l001_wrap_" << op.arithmetic_op.substr(9)
                        << "_" << suffix(op.type) << "(" << value_name(op.inputs[0]) << ", "
                        << value_name(op.inputs[1]) << ");\n";
                } else if (op.kind == MirOpKind::Convert) {
                    out << "    " << result << " = (" << c_type(op.type, program) << ")"
                        << value_name(op.inputs[0]) << ";\n";
                } else if (op.kind == MirOpKind::NumParse) {
                    TypeId payload = *numeric_result_target(program, op.type);
                    ScalarType target = *scalar_from_id(payload);
                    bool signed_target = signed_integer_type(target);
                    out << "    { uint64_t l001_magnitude = 0; int l001_negative = 0;\n"
                        << "      int l001_error = l001_num_parse_decimal(" << value_name(op.inputs[0])
                        << ", (uint64_t)" << bound_c(target, false) << ", "
                        << (signed_target ? "1" : "0")
                        << ", &l001_magnitude, &l001_negative);\n"
                        << "      " << result << " = (" << c_type(op.type, program) << "){0};\n"
                        << "      if (l001_error) { " << result << ".l001_tag = 1U; "
                        << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = "
                        << "l001_error == 1 ? 0U : 1U; }\n"
                        << "      else { " << result << ".l001_tag = 0U;\n";
                    if (signed_target) {
                        out << "        " << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = "
                            << "l001_negative ? (l001_magnitude == (uint64_t)"
                            << bound_c(target, false) << " + UINT64_C(1) ? "
                            << bound_c(target, true) << " : (" << c_type(payload, program)
                            << ")(-(int64_t)l001_magnitude)) : ("
                            << c_type(payload, program) << ")l001_magnitude;\n";
                    } else {
                        out << "        " << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = ("
                            << c_type(payload, program) << ")l001_magnitude;\n";
                    }
                    out << "      }\n    }\n";
                } else if (op.kind == MirOpKind::NumConvert) {
                    TypeId payload = *numeric_result_target(program, op.type);
                    ScalarType target = *scalar_from_id(payload);
                    ScalarType source_type = *scalar_from_id(values.at(op.inputs[0]));
                    std::string value = value_name(op.inputs[0]);
                    std::string upper = bound_c(target, false);
                    std::string range;
                    if (floating_type(source_type)) {
                        unsigned width = integer_width(target);
                        unsigned exponent = signed_integer_type(target) ? width - 1 : width;
                        std::string high = "0x1p" + std::to_string(exponent) + "L";
                        std::string low = signed_integer_type(target) ? "-" + high : "0.0L";
                        range = "(long double)" + value + " < " + low +
                                " || (long double)" + value + " >= " + high;
                    } else if (signed_integer_type(source_type)) {
                        if (signed_integer_type(target))
                            range = "(int64_t)" + value + " < (int64_t)" + bound_c(target, true) +
                                    " || (int64_t)" + value + " > (int64_t)" + upper;
                        else range = value + " < 0 || (uint64_t)" + value + " > (uint64_t)" + upper;
                    } else range = "(uint64_t)" + value + " > (uint64_t)" + upper;
                    out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n";
                    if (floating_type(source_type))
                        out << "    if (!isfinite(" << value << ")) { " << result
                            << ".l001_tag = 1U; " << result
                            << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = 2U; }\n"
                            << "    else ";
                    else out << "    ";
                    out << "if (" << range << ") { " << result << ".l001_tag = 1U; "
                        << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = 1U; }\n"
                        << "    else { " << result << ".l001_tag = 0U; "
                        << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = ("
                        << c_type(payload, program) << ")" << value << "; }\n";
                } else if (op.kind == MirOpKind::NumFormat) {
                    ScalarType source_type = *scalar_from_id(values.at(op.inputs[0]));
                    std::string helper = floating_type(source_type) ?
                        (source_type == ScalarType::F32 ? "f32" : "f64") :
                        (signed_integer_type(source_type) ? "i64" : "u64");
                    out << "    " << result << " = l001_num_format_" << helper << "("
                        << value_name(op.inputs[0]) << ", " << line << ");\n";
                } else if (op.kind == MirOpKind::Text) {
                    if (op.arithmetic_op == "from_utf8") {
                        std::string bytes = value_name(op.inputs[0]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (!l001_valid_utf8(" << bytes << "->data, " << bytes
                            << "->length)) {\n"
                            << "        " << result << ".l001_tag = 1U;\n"
                            << "        " << result
                            << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = 0U;\n"
                            << "    } else {\n"
                            << "        " << result << ".l001_tag = 0U;\n"
                            << "        " << result
                            << ".l001_payload.l001_variant_Ok.l001_slot_0 = "
                            << "l001_text_from_utf8(" << bytes << "->data, " << bytes
                            << "->length, " << line << ");\n"
                            << "    }\n";
                    } else if (op.arithmetic_op == "byte_at") {
                        std::string source = value_name(op.inputs[0]);
                        std::string index = value_name(op.inputs[1]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (" << index << " < " << source << "->length) {\n"
                            << "        " << result << ".l001_tag = 0U;\n"
                            << "        " << result
                            << ".l001_payload.l001_variant_Some.l001_slot_0 = "
                            << source << "->data[" << index << "];\n"
                            << "    } else { " << result << ".l001_tag = 1U; }\n";
                    } else if (op.arithmetic_op == "find_byte") {
                        std::string source = value_name(op.inputs[0]);
                        std::string needle = value_name(op.inputs[1]);
                        std::string start = value_name(op.inputs[2]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (" << start << " < " << source << "->length) {\n"
                            << "        const void *l001_found = memchr(" << source << "->data + "
                            << start << ", (int)" << needle << ", " << source << "->length - "
                            << start << ");\n"
                            << "        if (l001_found) {\n"
                            << "            " << result << ".l001_tag = 0U;\n"
                            << "            " << result
                            << ".l001_payload.l001_variant_Some.l001_slot_0 = "
                            << "(size_t)((const unsigned char *)l001_found - " << source << "->data);\n"
                            << "        } else { " << result << ".l001_tag = 1U; }\n"
                            << "    } else { " << result << ".l001_tag = 1U; }\n";
                    } else if (op.arithmetic_op == "to_bytes") {
                        std::string source = value_name(op.inputs[0]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){NULL, 0, 0};\n"
                            << "    if (" << source << "->length) {\n"
                            << "        " << result << ".data = (uint8_t *)l001_array_grow(NULL, 0, &"
                            << result << ".capacity, " << source << "->length, sizeof(uint8_t), "
                            << line << ");\n"
                            << "        memcpy(" << result << ".data, " << source << "->data, "
                            << source << "->length);\n"
                            << "        " << result << ".length = " << source << "->length;\n"
                            << "    }\n";
                    } else if (op.arithmetic_op == "slice_utf8") {
                        std::string source = value_name(op.inputs[0]);
                        std::string start = value_name(op.inputs[1]);
                        std::string end = value_name(op.inputs[2]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (" << start << " > " << end << " || " << end << " > "
                            << source << "->length || (" << start << " < " << source
                            << "->length && (" << source << "->data[" << start
                            << "] & 0xc0U) == 0x80U) || (" << end << " < " << source
                            << "->length && (" << source << "->data[" << end
                            << "] & 0xc0U) == 0x80U)) {\n"
                            << "        " << result << ".l001_tag = 1U;\n"
                            << "        " << result
                            << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = 0U;\n"
                            << "    } else {\n"
                            << "        size_t l001_slice_len = " << end << " - " << start << ";\n"
                            << "        const unsigned char *l001_slice_ptr = l001_slice_len ? ("
                            << source << "->data + " << start << ") : NULL;\n"
                            << "        if (!l001_valid_utf8(l001_slice_ptr, l001_slice_len)) {\n"
                            << "            " << result << ".l001_tag = 1U;\n"
                            << "            " << result
                            << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = 0U;\n"
                            << "        } else {\n"
                            << "            " << result << ".l001_tag = 0U;\n"
                            << "            " << result
                            << ".l001_payload.l001_variant_Ok.l001_slot_0 = "
                            << "l001_text_from_utf8(l001_slice_ptr, l001_slice_len, "
                            << line << ");\n"
                            << "        }\n"
                            << "    }\n";
                    } else if (op.arithmetic_op == "split") {
                        std::string source = value_name(op.inputs[0]);
                        std::string delim = value_name(op.inputs[1]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){NULL, 0, 0};\n"
                            << "    {\n"
                            << "        const unsigned char *l001_sdata = " << source << "->data;\n"
                            << "        size_t l001_slen = " << source << "->length;\n"
                            << "        const unsigned char *l001_ddata = " << delim << "->data;\n"
                            << "        size_t l001_dlen = " << delim << "->length;\n"
                            << "        if (l001_dlen == 0) {\n"
                            << "            size_t l001_pos = 0;\n"
                            << "            while (l001_pos < l001_slen) {\n"
                            << "                unsigned char l001_b = l001_sdata[l001_pos];\n"
                            << "                size_t l001_w = l001_b < 0x80U ? 1U : (l001_b >= 0xc2U && l001_b <= 0xdfU) ? 2U : (l001_b >= 0xe0U && l001_b <= 0xefU) ? 3U : 4U;\n"
                            << "                if (l001_w > l001_slen - l001_pos) l001_w = l001_slen - l001_pos;\n"
                            << "                l001_text l001_part = l001_text_allocate(l001_w, " << line << ");\n"
                            << "                memcpy(l001_part.owner->bytes, l001_sdata + l001_pos, l001_w);\n"
                            << "                " << result << ".data = (l001_text *)l001_array_grow(" << result
                            << ".data, " << result << ".length, &" << result << ".capacity, "
                            << result << ".length + 1U, sizeof(l001_text), " << line << ");\n"
                            << "                " << result << ".data[" << result << ".length++] = l001_part;\n"
                            << "                l001_pos += l001_w;\n"
                            << "            }\n"
                            << "        } else {\n"
                            << "            size_t l001_pos = 0;\n"
                            << "            size_t l001_i = 0;\n"
                            << "            while (l001_i + l001_dlen <= l001_slen) {\n"
                            << "                if (l001_sdata[l001_i] == l001_ddata[0] && memcmp(l001_sdata + l001_i, l001_ddata, l001_dlen) == 0) {\n"
                            << "                    size_t l001_plen = l001_i - l001_pos;\n"
                            << "                    l001_text l001_part = l001_text_allocate(l001_plen, " << line << ");\n"
                            << "                    if (l001_plen) memcpy(l001_part.owner->bytes, l001_sdata + l001_pos, l001_plen);\n"
                            << "                    " << result << ".data = (l001_text *)l001_array_grow(" << result
                            << ".data, " << result << ".length, &" << result << ".capacity, "
                            << result << ".length + 1U, sizeof(l001_text), " << line << ");\n"
                            << "                    " << result << ".data[" << result << ".length++] = l001_part;\n"
                            << "                    l001_pos = l001_i + l001_dlen;\n"
                            << "                    l001_i = l001_pos;\n"
                            << "                } else { ++l001_i; }\n"
                            << "            }\n"
                            << "            size_t l001_tail = l001_slen - l001_pos;\n"
                            << "            l001_text l001_part = l001_text_allocate(l001_tail, " << line << ");\n"
                            << "            if (l001_tail) memcpy(l001_part.owner->bytes, l001_sdata + l001_pos, l001_tail);\n"
                            << "            " << result << ".data = (l001_text *)l001_array_grow(" << result
                            << ".data, " << result << ".length, &" << result << ".capacity, "
                            << result << ".length + 1U, sizeof(l001_text), " << line << ");\n"
                            << "            " << result << ".data[" << result << ".length++] = l001_part;\n"
                            << "        }\n"
                            << "    }\n";
                    } else {
                        out << "    " << result << " = l001_text_" << op.arithmetic_op << "(";
                        for (size_t i = 0; i < op.inputs.size(); ++i) {
                            if (i) out << ", ";
                            out << value_name(op.inputs[i]);
                        }
                        if (op.arithmetic_op == "clone" || op.arithmetic_op == "concat" ||
                            op.arithmetic_op == "trim")
                            out << ", " << line;
                        out << ");\n";
                    }
                } else if (op.kind == MirOpKind::Console) {
                    bool error = op.arithmetic_op.starts_with("eprint_");
                    std::string kind = op.arithmetic_op.substr(error ? 7 : 6);
                    out << "    l001_console_print_" << kind << "("
                        << (error ? "stderr" : "stdout") << ", " << value_name(op.inputs[0])
                        << ", " << line << ");\n"
                        << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::Process) {
                    if (op.arithmetic_op == "arg_count") {
                        out << "#ifdef L001_HAS_IO_MOCK\n"
                            << "    if (l001_active_io_mock) { " << result << " = l001_active_io_mock->args_len; } else\n"
                            << "#endif\n"
                            << "    { " << result << " = (size_t)l001_process_argc; }\n";
                    } else {
                        std::string index = value_name(op.inputs[0]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "#ifdef L001_HAS_IO_MOCK\n"
                            << "    if (l001_active_io_mock) {\n"
                            << "        if (" << index << " < l001_active_io_mock->args_len) {\n"
                            << "            " << result << ".l001_tag = 0U;\n"
                            << "            " << result << ".l001_payload.l001_variant_Some.l001_slot_0 = "
                            << "l001_text_from_utf8(l001_active_io_mock->args[" << index << "].data, "
                            << "l001_active_io_mock->args[" << index << "].len, " << line << ");\n"
                            << "        } else { " << result << ".l001_tag = 1U; }\n"
                            << "    } else\n"
                            << "#endif\n"
                            << "    if (" << index << " < (size_t)l001_process_argc) {\n"
                            << "        const char *l001_arg = l001_process_argv[" << index << "];\n"
                            << "        " << result << ".l001_tag = 0U;\n"
                            << "        " << result << ".l001_payload.l001_variant_Some.l001_slot_0 = "
                            << "l001_text_from_utf8((const unsigned char *)l001_arg, "
                            << "strlen(l001_arg), " << line << ");\n"
                            << "    } else { " << result << ".l001_tag = 1U; }\n";
                    }
                } else if (op.kind == MirOpKind::Env) {
                    out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n";
                    if (op.arithmetic_op == "get") {
                        out << "    { l001_text l001_ev = {NULL, 0, NULL};\n"
                            << "      if (l001_env_var(" << value_name(op.inputs[0]) << ", &l001_ev, " << line << ")) {\n"
                            << "          " << result << ".l001_tag = 0U;\n"
                            << "          " << result << ".l001_payload.l001_variant_Some.l001_slot_0 = l001_ev;\n"
                            << "      } else { " << result << ".l001_tag = 1U; }\n"
                            << "    }\n";
                    } else {
                        out << "    { l001_text l001_cwd = {NULL, 0, NULL};\n"
                            << "      int l001_error = l001_env_current_dir(&l001_cwd);\n"
                            << "      if (l001_error) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_field_code = (int64_t)l001_error; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_cwd; }\n"
                            << "    }\n";
                    }
                } else if (op.kind == MirOpKind::Path) {
                    if (op.arithmetic_op == "is_absolute") {
                        out << "    " << result << " = l001_path_is_absolute(" << value_name(op.inputs[0]) << ");\n";
                    } else if (op.arithmetic_op == "join") {
                        out << "    " << result << " = l001_path_join(" << value_name(op.inputs[0]) << ", "
                            << value_name(op.inputs[1]) << ", " << line << ");\n";
                    } else {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { l001_text l001_pv = {NULL, 0, NULL};\n"
                            << "      if (l001_path_" << op.arithmetic_op << "(" << value_name(op.inputs[0])
                            << ", &l001_pv, " << line << ")) {\n"
                            << "          " << result << ".l001_tag = 0U;\n"
                            << "          " << result << ".l001_payload.l001_variant_Some.l001_slot_0 = l001_pv;\n"
                            << "      } else { " << result << ".l001_tag = 1U; }\n"
                            << "    }\n";
                    }
                } else if (op.kind == MirOpKind::Math) {
                    const auto& mop = op.arithmetic_op;
                    if (mop == "is_finite") {
                        out << "    " << result << " = isfinite(" << value_name(op.inputs[0]) << ") ? 1 : 0;\n";
                    } else if (mop == "pow" || mop == "min" || mop == "max") {
                        std::string fn = mop == "pow" ? "pow" : mop == "min" ? "fmin" : "fmax";
                        out << "    " << result << " = " << fn << "(" << value_name(op.inputs[0])
                            << ", " << value_name(op.inputs[1]) << ");\n";
                    } else {
                        std::string fn = mop == "ln" ? "log" : mop == "abs" ? "fabs" : mop;
                        out << "    " << result << " = " << fn << "(" << value_name(op.inputs[0]) << ");\n";
                    }
                } else if (op.kind == MirOpKind::IoMock) {
                    const auto& iop = op.arithmetic_op;
                    if (iop == "mock_begin") {
                        out << "    " << result << " = l001_io_mock_begin(" << line << ");\n";
                    } else if (iop == "mock_set_file") {
                        out << "    l001_io_mock_set_file(" << value_name(op.inputs[0]) << ", "
                            << value_name(op.inputs[1]) << ", " << value_name(op.inputs[2])
                            << ", " << line << ");\n    " << result << " = 0;\n";
                    } else if (iop == "mock_set_env") {
                        out << "    l001_io_mock_set_env(" << value_name(op.inputs[0]) << ", "
                            << value_name(op.inputs[1]) << ", " << value_name(op.inputs[2])
                            << ", " << line << ");\n    " << result << " = 0;\n";
                    } else if (iop == "mock_set_cwd") {
                        out << "    l001_io_mock_set_cwd(" << value_name(op.inputs[0]) << ", "
                            << value_name(op.inputs[1]) << ", " << line << ");\n    " << result << " = 0;\n";
                    } else if (iop == "mock_set_args") {
                        std::string arr = value_name(op.inputs[1]);
                        out << "    l001_io_mock_set_args(" << value_name(op.inputs[0]) << ", "
                            << arr << "->data, " << arr << "->length, " << line << ");\n    "
                            << result << " = 0;\n";
                    } else if (iop == "mock_stdout") {
                        out << "    " << result << " = l001_io_mock_stdout(" << value_name(op.inputs[0])
                            << ", " << line << ");\n";
                    } else if (iop == "mock_stderr") {
                        out << "    " << result << " = l001_io_mock_stderr(" << value_name(op.inputs[0])
                            << ", " << line << ");\n";
                    } else if (iop == "mock_get_file") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { l001_text l001_mf = {NULL, 0, NULL};\n"
                            << "      if (l001_io_mock_get_file(" << value_name(op.inputs[0]) << ", "
                            << value_name(op.inputs[1]) << ", &l001_mf, " << line << ")) {\n"
                            << "          " << result << ".l001_tag = 0U;\n"
                            << "          " << result << ".l001_payload.l001_variant_Some.l001_slot_0 = l001_mf;\n"
                            << "      } else { " << result << ".l001_tag = 1U; }\n"
                            << "    }\n";
                    }
                } else if (op.kind == MirOpKind::Fs) {
                    if (op.arithmetic_op == "exists" || op.arithmetic_op == "is_file" ||
                        op.arithmetic_op == "is_dir") {
                        out << "    " << result << " = l001_fs_" << op.arithmetic_op << "("
                            << value_name(op.inputs[0]) << ");\n";
                    } else if (op.arithmetic_op == "mkdir_all") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { int l001_error = l001_fs_mkdir_all(" << value_name(op.inputs[0]) << ");\n"
                            << "      if (l001_error) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_field_code = (int64_t)l001_error; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = 0; }\n"
                            << "    }\n";
                    } else if (op.arithmetic_op == "list_dir") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { l001_text *l001_items = NULL; size_t l001_len = 0, l001_cap = 0;\n"
                            << "      int l001_error = l001_fs_list_dir(" << value_name(op.inputs[0])
                            << ", &l001_items, &l001_len, &l001_cap);\n"
                            << "      if (l001_error) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_field_code = (int64_t)l001_error; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = ("
                            << c_type(SemanticModel::intern_type("Array<Text>"), program)
                            << "){l001_items, l001_len, l001_cap}; }\n"
                            << "    }\n";
                    } else if (op.arithmetic_op == "open_read" || op.arithmetic_op == "open_write") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n";
                        std::string path = value_name(op.inputs[0]);
                        int writable = op.arithmetic_op == "open_write" ? 1 : 0;
                        out << "    { l001_file l001_opened = {NULL, 1, 0};\n"
                            << "      int l001_error = l001_file_open(" << path << ", " << writable << ", &l001_opened);\n"
                            << "      if (l001_error) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_field_code = (int64_t)l001_error; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_opened; }\n"
                            << "    }\n";
                    } else if (op.arithmetic_op == "read_chunk") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n";
                        std::string file = value_name(op.inputs[0]);
                        std::string max_bytes = value_name(op.inputs[1]);
                        out << "    { l001_fs_buffer l001_data = {NULL, 0, 0};\n"
                            << "      int l001_error = l001_file_read_chunk(" << file << ", " << max_bytes << ", &l001_data);\n"
                            << "      if (l001_error) { free(l001_data.data); " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_field_code = (int64_t)l001_error; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = ("
                            << c_type(SemanticModel::intern_type("Array<U8>"), program)
                            << "){l001_data.data, l001_data.length, l001_data.capacity}; }\n"
                            << "    }\n";
                    } else if (op.arithmetic_op == "write_chunk") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n";
                        std::string file = value_name(op.inputs[0]);
                        std::string input = value_name(op.inputs[1]);
                        out << "    { size_t l001_written = 0;\n"
                            << "      int l001_error = l001_file_write_chunk(" << file << ", "
                            << input << "->data, " << input << "->length, &l001_written);\n"
                            << "      if (l001_error) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_field_code = (int64_t)l001_error; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_written; }\n"
                            << "    }\n";
                    } else if (op.arithmetic_op == "flush") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n";
                        std::string file = value_name(op.inputs[0]);
                        out << "    { int l001_error = l001_file_flush(" << file << ");\n"
                            << "      if (l001_error) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_field_code = (int64_t)l001_error; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = 0; }\n"
                            << "    }\n";
                    } else if (op.arithmetic_op == "close") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n";
                        std::string file = value_name(op.inputs[0]);
                        out << "    { int l001_error = l001_file_close(" << file << ");\n"
                            << "      if (l001_error) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_field_code = (int64_t)l001_error; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = 0; }\n"
                            << "    }\n";
                    } else if (op.arithmetic_op == "read_bytes" || op.arithmetic_op == "read_text") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n";
                        bool bytes = op.arithmetic_op == "read_bytes";
                        std::string path = value_name(op.inputs[0]);
                        out << "    { l001_fs_buffer l001_data = {NULL, 0, 0};\n"
                            << "      int l001_error = l001_fs_read(" << path << ", &l001_data);\n";
                        if (!bytes) {
                            out << "      l001_text l001_decoded = {0};\n";
                            out << "      if (!l001_error && !l001_valid_utf8(l001_data.data, l001_data.length)) "
                                   "l001_error = EILSEQ;\n";
                            out << "      if (!l001_error) l001_error = "
                                   "l001_text_try_copy_valid(l001_data.data, l001_data.length, "
                                   "&l001_decoded);\n";
                        }
                        out << "      if (l001_error) { free(l001_data.data); " << result
                            << ".l001_tag = 1U; " << result
                            << ".l001_payload.l001_variant_Err.l001_slot_0.l001_field_code = "
                            << "(int64_t)l001_error; }\n"
                            << "      else { " << result << ".l001_tag = 0U;\n";
                        if (bytes)
                            out << "        " << result
                                << ".l001_payload.l001_variant_Ok.l001_slot_0 = ("
                                << c_type(SemanticModel::intern_type("Array<U8>"), program)
                                << "){l001_data.data, l001_data.length, l001_data.capacity};\n";
                        else
                            out << "        " << result
                                << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_decoded;\n"
                                << "        free(l001_data.data);\n";
                        out << "      }\n    }\n";
                    } else {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n";
                        std::string path = value_name(op.inputs[0]);
                        std::string input = value_name(op.inputs[1]);
                        out << "    { int l001_error = l001_fs_write(" << path << ", "
                            << input << "->data, " << input << "->length);\n"
                            << "      if (l001_error) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_field_code = "
                            << "(int64_t)l001_error; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = 0; }\n"
                            << "    }\n";
                    }
                } else if (op.kind == MirOpKind::Tensor) {
                    const auto& top = op.arithmetic_op;
                    if (top == "rows") {
                        out << "    " << result << " = " << value_name(op.inputs[0]) << "->node ? "
                            << value_name(op.inputs[0]) << "->node->rows : 0;\n";
                    } else if (top == "cols") {
                        out << "    " << result << " = " << value_name(op.inputs[0]) << "->node ? "
                            << value_name(op.inputs[0]) << "->node->cols : 0;\n";
                    } else if (top == "is_f64") {
                        out << "    " << result << " = (" << value_name(op.inputs[0]) << "->node && "
                            << value_name(op.inputs[0]) << "->node->dtype == L001_TENSOR_DTYPE_F64) ? 1 : 0;\n";
                    } else if (top == "is_gpu") {
                        out << "    " << result << " = (" << value_name(op.inputs[0]) << "->node && "
                            << value_name(op.inputs[0]) << "->node->device_kind == L001_TENSOR_DEV_GPU) ? 1 : 0;\n";
                    } else if (top == "gpu_available") {
                        out << "    " << result << " = l001_tensor_gpu_available();\n";
                    } else if (top == "to_gpu" || top == "to_cpu") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { l001_tensor l001_t = {NULL};\n"
                            << "      int l001_terr = l001_tensor_" << top << "("
                            << value_name(op.inputs[0]) << ", &l001_t);\n"
                            << "      if (l001_terr >= 0) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = (uint32_t)l001_terr; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_t; }\n"
                            << "    }\n";
                    } else if (top == "zero_grad") {
                        out << "    l001_tensor_zero_grad(" << value_name(op.inputs[0]) << ");\n"
                            << "    " << result << " = 0;\n";
                    } else if (top == "from_f64" || top == "from_f32") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { l001_tensor l001_t = {NULL};\n"
                            << "      int l001_terr = l001_tensor_" << top << "("
                            << value_name(op.inputs[0]) << ", " << value_name(op.inputs[1]) << ", "
                            << value_name(op.inputs[2]) << "->data, " << value_name(op.inputs[2])
                            << "->length, " << value_name(op.inputs[3]) << ", &l001_t);\n"
                            << "      if (l001_terr >= 0) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = (uint32_t)l001_terr; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_t; }\n"
                            << "    }\n";
                    } else if (top == "add" || top == "sub" || top == "mul" || top == "matmul" ||
                               top == "add_bias" || top == "mse_loss" || top == "softmax_ce_loss" ||
                               top == "concat_cols") {
                        std::string code =
                            top == "add" ? "L001_TOP_ADD" :
                            top == "sub" ? "L001_TOP_SUB" :
                            top == "mul" ? "L001_TOP_MUL" :
                            top == "matmul" ? "L001_TOP_MATMUL" :
                            top == "add_bias" ? "L001_TOP_ADD_BIAS" :
                            top == "mse_loss" ? "L001_TOP_MSE_LOSS" :
                            top == "softmax_ce_loss" ? "L001_TOP_SOFTMAX_CE_LOSS" : "L001_TOP_CONCAT_COLS";
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { l001_tensor l001_t = {NULL};\n"
                            << "      int l001_terr = l001_tensor_binary(" << value_name(op.inputs[0])
                            << ", " << value_name(op.inputs[1]) << ", " << code << ", &l001_t);\n"
                            << "      if (l001_terr >= 0) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = (uint32_t)l001_terr; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_t; }\n"
                            << "    }\n";
                    } else if (top == "reshape" || top == "slice_cols") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { l001_tensor l001_t = {NULL};\n"
                            << "      int l001_terr = l001_tensor_" << top << "(" << value_name(op.inputs[0])
                            << ", " << value_name(op.inputs[1]) << ", " << value_name(op.inputs[2])
                            << ", &l001_t);\n"
                            << "      if (l001_terr >= 0) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = (uint32_t)l001_terr; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_t; }\n"
                            << "    }\n";
                    } else if (top == "tanh" || top == "relu" || top == "sum" || top == "mean" ||
                               top == "scale" || top == "transpose" || top == "softmax" || top == "gelu") {
                        std::string code =
                            top == "tanh" ? "L001_TOP_TANH" :
                            top == "relu" ? "L001_TOP_RELU" :
                            top == "sum" ? "L001_TOP_SUM" :
                            top == "mean" ? "L001_TOP_MEAN" :
                            top == "scale" ? "L001_TOP_SCALE" :
                            top == "transpose" ? "L001_TOP_TRANSPOSE" :
                            top == "softmax" ? "L001_TOP_SOFTMAX" : "L001_TOP_GELU";
                        std::string arg = top == "scale" ? value_name(op.inputs[1]) : "0.0";
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { l001_tensor l001_t = {NULL};\n"
                            << "      int l001_terr = l001_tensor_unary(" << value_name(op.inputs[0])
                            << ", " << code << ", " << arg << ", &l001_t);\n"
                            << "      if (l001_terr >= 0) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = (uint32_t)l001_terr; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_t; }\n"
                            << "    }\n";
                    } else if (top == "layer_norm") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { l001_tensor l001_t = {NULL};\n"
                            << "      int l001_terr = l001_tensor_layer_norm(" << value_name(op.inputs[0])
                            << ", " << value_name(op.inputs[1]) << ", " << value_name(op.inputs[2])
                            << ", " << value_name(op.inputs[3]) << ", &l001_t);\n"
                            << "      if (l001_terr >= 0) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = (uint32_t)l001_terr; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_t; }\n"
                            << "    }\n";
                    } else if (top == "embedding") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { l001_tensor l001_t = {NULL};\n"
                            << "      int l001_terr = l001_tensor_embedding(" << value_name(op.inputs[0])
                            << ", " << value_name(op.inputs[1]) << "->data, "
                            << value_name(op.inputs[1]) << "->length, &l001_t);\n"
                            << "      if (l001_terr >= 0) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = (uint32_t)l001_terr; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_t; }\n"
                            << "    }\n";
                    } else if (top == "backward" || top == "sgd_step" || top == "adamw_step") {
                        std::string call;
                        if (top == "backward") {
                            call = "l001_tensor_backward(" + value_name(op.inputs[0]) + ")";
                        } else if (top == "sgd_step") {
                            call = "l001_tensor_sgd_step(" + value_name(op.inputs[0]) + ", " + value_name(op.inputs[1]) + ")";
                        } else {
                            call = "l001_tensor_adamw_step(" + value_name(op.inputs[0]) + ", " +
                                   value_name(op.inputs[1]) + ", " + value_name(op.inputs[2]) + ", " +
                                   value_name(op.inputs[3]) + ", " + value_name(op.inputs[4]) + ", " +
                                   value_name(op.inputs[5]) + ", " + value_name(op.inputs[6]) + ", " +
                                   value_name(op.inputs[7]) + ", " + value_name(op.inputs[8]) + ")";
                        }
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { int l001_terr = " << call << ";\n"
                            << "      if (l001_terr >= 0) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = (uint32_t)l001_terr; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = 0; }\n"
                            << "    }\n";
                    } else if (top == "grad_norm" || top == "clip_grad_norm") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { double l001_gn = 0.0;\n"
                            << "      int l001_terr = "
                            << (top == "grad_norm"
                                ? "l001_tensor_grad_norm(" + value_name(op.inputs[0]) + ", &l001_gn)"
                                : "l001_tensor_clip_grad_norm(" + value_name(op.inputs[0]) + ", " + value_name(op.inputs[1]) + ", &l001_gn)")
                            << ";\n"
                            << "      if (l001_terr >= 0) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = (uint32_t)l001_terr; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_gn; }\n"
                            << "    }\n";
                    } else if (top == "argmax_row") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { size_t l001_best = 0;\n"
                            << "      int l001_terr = l001_tensor_argmax_row(" << value_name(op.inputs[0])
                            << ", " << value_name(op.inputs[1]) << ", &l001_best);\n"
                            << "      if (l001_terr >= 0) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = (uint32_t)l001_terr; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_best; }\n"
                            << "    }\n";
                    } else if (top == "item_f64" || top == "item_f32") {
                        bool is_f64 = top == "item_f64";
                        std::string src = value_name(op.inputs[0]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (!" << src << "->node || " << src << "->node->rows != 1 || "
                            << src << "->node->cols != 1) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = L001_TENSOR_ERR_INVALID_OP; }\n"
                            << "    else if (" << src << "->node->device_kind != L001_TENSOR_DEV_CPU) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = L001_TENSOR_ERR_DEVICE_MISMATCH; }\n"
                            << "    else if (" << src << "->node->dtype != "
                            << (is_f64 ? "L001_TENSOR_DTYPE_F64" : "L001_TENSOR_DTYPE_F32")
                            << ") { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = L001_TENSOR_ERR_DTYPE_MISMATCH; }\n"
                            << "    else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = "
                            << src << "->node->" << (is_f64 ? "data_f64[0]" : "data_f32[0]") << "; }\n";
                    } else {
                        bool is_f64 = top == "to_f64" || top == "grad_f64";
                        bool is_grad = top == "grad_f64" || top == "grad_f32";
                        std::string src = value_name(op.inputs[0]);
                        std::string arr_t = c_type(SemanticModel::intern_type(is_f64 ? "Array<F64>" : "Array<F32>"), program);
                        std::string elem_c = is_f64 ? "double" : "float";
                        std::string field = is_grad ? (is_f64 ? "grad_f64" : "grad_f32")
                                                    : (is_f64 ? "data_f64" : "data_f32");
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (!" << src << "->node) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = L001_TENSOR_ERR_INVALID_OP; }\n"
                            << "    else if (" << src << "->node->device_kind != L001_TENSOR_DEV_CPU) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = L001_TENSOR_ERR_DEVICE_MISMATCH; }\n"
                            << "    else if (" << src << "->node->dtype != "
                            << (is_f64 ? "L001_TENSOR_DTYPE_F64" : "L001_TENSOR_DTYPE_F32")
                            << ") { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = L001_TENSOR_ERR_DTYPE_MISMATCH; }\n";
                        if (is_grad) {
                            out << "    else if (!" << src << "->node->requires_grad) { " << result << ".l001_tag = 1U; "
                                << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = L001_TENSOR_ERR_NO_GRAD; }\n";
                        }
                        out << "    else {\n"
                            << "        size_t l001_cnt = " << src << "->node->count;\n"
                            << "        " << elem_c << " *l001_buf = (" << elem_c << " *)calloc(l001_cnt, sizeof(" << elem_c << "));\n"
                            << "        if (!l001_buf) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = L001_TENSOR_ERR_OOM; }\n"
                            << "        else {\n"
                            << "            if (" << src << "->node->" << field << ") memcpy(l001_buf, "
                            << src << "->node->" << field << ", l001_cnt * sizeof(" << elem_c << "));\n"
                            << "            " << result << ".l001_tag = 0U;\n"
                            << "            " << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = ("
                            << arr_t << "){l001_buf, l001_cnt, l001_cnt};\n"
                            << "        }\n"
                            << "    }\n";
                    }
                } else if (op.kind == MirOpKind::Json) {
                    const auto& jop = op.arithmetic_op;
                    if (jop == "null") {
                        out << "    " << result << " = l001_json_null_val(" << line << ");\n";
                    } else if (jop == "from_bool") {
                        out << "    " << result << " = l001_json_from_bool_val(" << value_name(op.inputs[0]) << ", " << line << ");\n";
                    } else if (jop == "from_i64") {
                        out << "    " << result << " = l001_json_from_i64_val(" << value_name(op.inputs[0]) << ", " << line << ");\n";
                    } else if (jop == "from_text") {
                        out << "    " << result << " = l001_json_from_text_val(" << value_name(op.inputs[0]) << ", " << line << ");\n";
                    } else if (jop == "clone") {
                        out << "    " << result << " = (l001_json){l001_json_clone_node(" << value_name(op.inputs[0]) << "->node, " << line << ")};\n";
                    } else if (jop == "stringify") {
                        out << "    " << result << " = l001_json_stringify_val(" << value_name(op.inputs[0]) << ", " << line << ");\n";
                    } else if (jop == "parse" || jop == "from_f64") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { l001_json l001_j = {NULL};\n"
                            << "      int l001_jerr = "
                            << (jop == "parse" ? "l001_json_parse_text(" : "l001_json_from_f64_val(")
                            << value_name(op.inputs[0]) << ", &l001_j);\n"
                            << "      if (l001_jerr >= 0) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = (uint32_t)l001_jerr; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_j; }\n"
                            << "    }\n";
                    } else if (jop == "kind") {
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    " << result << ".l001_tag = " << value_name(op.inputs[0])
                            << "->node ? " << value_name(op.inputs[0]) << "->node->kind : L001_JSON_KIND_NULL;\n";
                    } else if (jop == "len") {
                        std::string src = value_name(op.inputs[0]);
                        out << "    " << result << " = (" << src << "->node && (" << src
                            << "->node->kind == L001_JSON_KIND_ARRAY || " << src
                            << "->node->kind == L001_JSON_KIND_OBJECT)) ? " << src << "->node->len : 0;\n";
                    } else if (jop == "as_bool") {
                        std::string src = value_name(op.inputs[0]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (" << src << "->node && " << src << "->node->kind == L001_JSON_KIND_BOOL) {\n"
                            << "        " << result << ".l001_tag = 0U;\n"
                            << "        " << result << ".l001_payload.l001_variant_Some.l001_slot_0 = " << src << "->node->bool_val;\n"
                            << "    } else { " << result << ".l001_tag = 1U; }\n";
                    } else if (jop == "as_i64") {
                        std::string src = value_name(op.inputs[0]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (" << src << "->node && " << src << "->node->kind == L001_JSON_KIND_NUMBER && " << src << "->node->has_i64) {\n"
                            << "        " << result << ".l001_tag = 0U;\n"
                            << "        " << result << ".l001_payload.l001_variant_Some.l001_slot_0 = " << src << "->node->i64_val;\n"
                            << "    } else { " << result << ".l001_tag = 1U; }\n";
                    } else if (jop == "as_f64") {
                        std::string src = value_name(op.inputs[0]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (" << src << "->node && " << src << "->node->kind == L001_JSON_KIND_NUMBER) {\n"
                            << "        " << result << ".l001_tag = 0U;\n"
                            << "        " << result << ".l001_payload.l001_variant_Some.l001_slot_0 = " << src << "->node->f64_val;\n"
                            << "    } else { " << result << ".l001_tag = 1U; }\n";
                    } else if (jop == "as_text") {
                        std::string src = value_name(op.inputs[0]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (" << src << "->node && " << src << "->node->kind == L001_JSON_KIND_STRING) {\n"
                            << "        " << result << ".l001_tag = 0U;\n"
                            << "        " << result << ".l001_payload.l001_variant_Some.l001_slot_0 = "
                            << "l001_text_from_utf8(" << src << "->node->str_data, " << src << "->node->str_len, " << line << ");\n"
                            << "    } else { " << result << ".l001_tag = 1U; }\n";
                    } else if (jop == "get_index") {
                        std::string src = value_name(op.inputs[0]);
                        std::string idx = value_name(op.inputs[1]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (" << src << "->node && " << src << "->node->kind == L001_JSON_KIND_ARRAY && " << idx << " < " << src << "->node->len) {\n"
                            << "        " << result << ".l001_tag = 0U;\n"
                            << "        " << result << ".l001_payload.l001_variant_Some.l001_slot_0 = (l001_json){l001_json_clone_node("
                            << src << "->node->items[" << idx << "], " << line << ")};\n"
                            << "    } else { " << result << ".l001_tag = 1U; }\n";
                    } else if (jop == "get_key") {
                        std::string src = value_name(op.inputs[0]);
                        std::string key = value_name(op.inputs[1]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    { const l001_json_node *l001_jf = l001_json_find_key(" << src << "->node, " << key << ");\n"
                            << "      if (l001_jf) { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Some.l001_slot_0 = (l001_json){l001_json_clone_node(l001_jf, " << line << ")}; }\n"
                            << "      else { " << result << ".l001_tag = 1U; }\n"
                            << "    }\n";
                    } else if (jop == "keys") {
                        std::string src = value_name(op.inputs[0]);
                        std::string arr_c = c_type(SemanticModel::intern_type("Array<Text>"), program);
                        out << "    { size_t l001_kn = (" << src << "->node && " << src
                            << "->node->kind == L001_JSON_KIND_OBJECT) ? " << src << "->node->len : 0;\n"
                            << "      " << arr_c << " l001_ka = " << arr_c << "_new(l001_kn, " << line << ");\n"
                            << "      for (size_t l001_ki = 0; l001_ki < l001_kn; ++l001_ki)\n"
                            << "          l001_ka.data[l001_ki] = l001_text_from_utf8(" << src
                            << "->node->entries[l001_ki].key, " << src << "->node->entries[l001_ki].key_len, " << line << ");\n"
                            << "      " << result << " = l001_ka;\n"
                            << "    }\n";
                    } else if (jop == "from_array") {
                        std::string src = value_name(op.inputs[0]);
                        out << "    { l001_json_node *l001_ja = l001_json_alloc_node(L001_JSON_KIND_ARRAY);\n"
                            << "      if (!l001_ja) l001_json_resource_trap(" << line << ", \"out of memory\");\n"
                            << "      if (" << src << ".length > 0) {\n"
                            << "          l001_ja->items = (l001_json_node **)malloc(" << src << ".length * sizeof(l001_json_node *));\n"
                            << "          if (!l001_ja->items) { free(l001_ja); l001_json_resource_trap(" << line << ", \"out of memory\"); }\n"
                            << "          for (size_t l001_ai = 0; l001_ai < " << src << ".length; ++l001_ai)\n"
                            << "              l001_ja->items[l001_ai] = " << src << ".data[l001_ai].node;\n"
                            << "          l001_ja->len = " << src << ".length; l001_ja->cap = " << src << ".length;\n"
                            << "      }\n"
                            << "      free(" << src << ".data);\n"
                            << "      " << result << " = (l001_json){l001_ja};\n"
                            << "    }\n";
                    } else if (jop == "to_array") {
                        std::string src = value_name(op.inputs[0]);
                        std::string arr_c = c_type(SemanticModel::intern_type("Array<Json>"), program);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (" << src << "->node && " << src << "->node->kind == L001_JSON_KIND_ARRAY) {\n"
                            << "        " << arr_c << " l001_ta = " << arr_c << "_new(" << src << "->node->len, " << line << ");\n"
                            << "        for (size_t l001_ti = 0; l001_ti < " << src << "->node->len; ++l001_ti)\n"
                            << "            l001_ta.data[l001_ti] = (l001_json){l001_json_clone_node(" << src << "->node->items[l001_ti], " << line << ")};\n"
                            << "        " << result << ".l001_tag = 0U;\n"
                            << "        " << result << ".l001_payload.l001_variant_Some.l001_slot_0 = l001_ta;\n"
                            << "    } else { " << result << ".l001_tag = 1U; }\n";
                    } else if (jop == "from_object") {
                        std::string src = value_name(op.inputs[0]);
                        out << "    { l001_json_node *l001_jo = l001_json_alloc_node(L001_JSON_KIND_OBJECT);\n"
                            << "      if (!l001_jo) l001_json_resource_trap(" << line << ", \"out of memory\");\n"
                            << "      for (size_t l001_oi = 0; l001_oi < " << src << ".length; ++l001_oi) {\n"
                            << "          size_t l001_kl = " << src << ".keys[l001_oi].length;\n"
                            << "          unsigned char *l001_kb = NULL;\n"
                            << "          if (l001_kl > 0) {\n"
                            << "              l001_kb = (unsigned char *)malloc(l001_kl);\n"
                            << "              if (!l001_kb) l001_json_resource_trap(" << line << ", \"out of memory\");\n"
                            << "              memcpy(l001_kb, " << src << ".keys[l001_oi].data, l001_kl);\n"
                            << "          }\n"
                            << "          if (l001_json_obj_put(l001_jo, l001_kb, l001_kl, " << src << ".values[l001_oi].node) != 0)\n"
                            << "              l001_json_resource_trap(" << line << ", \"out of memory\");\n"
                            << "          " << drop_name(text_type()) << "(" << src << ".keys[l001_oi]);\n"
                            << "      }\n"
                            << "      free(" << src << ".keys); free(" << src << ".values); free(" << src << ".buckets);\n"
                            << "      " << result << " = (l001_json){l001_jo};\n"
                            << "    }\n";
                    } else if (jop == "to_object") {
                        std::string src = value_name(op.inputs[0]);
                        TypeId map_id = SemanticModel::intern_type("Map<Text,Json>");
                        TypeId opt_j_id = SemanticModel::intern_type("Option<Json>");
                        std::string map_c = c_type(map_id, program);
                        std::string opt_j_c = c_type(opt_j_id, program);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (" << src << "->node && " << src << "->node->kind == L001_JSON_KIND_OBJECT) {\n"
                            << "        " << map_c << " l001_tm = {NULL, NULL, 0, 0, NULL, 0, 0};\n"
                            << "        for (size_t l001_mi = 0; l001_mi < " << src << "->node->len; ++l001_mi) {\n"
                            << "            l001_text l001_mk = l001_text_from_utf8(" << src
                            << "->node->entries[l001_mi].key, " << src << "->node->entries[l001_mi].key_len, " << line << ");\n"
                            << "            l001_json l001_mv = {l001_json_clone_node(" << src << "->node->entries[l001_mi].val, " << line << ")};\n"
                            << "            " << opt_j_c << " l001_mp = " << map_c << "_insert(&l001_tm, l001_mk, l001_mv, " << line << ");\n"
                            << "            " << drop_name(opt_j_id) << "(l001_mp);\n"
                            << "        }\n"
                            << "        " << result << ".l001_tag = 0U;\n"
                            << "        " << result << ".l001_payload.l001_variant_Some.l001_slot_0 = l001_tm;\n"
                            << "    } else { " << result << ".l001_tag = 1U; }\n";
                    }
                } else if (op.kind == MirOpKind::ArrayConstruct) {
                    std::string name = c_type(op.type, program);
                    out << "    " << result << " = " << name << "_new(" << op.inputs.size()
                        << ", " << line << ");\n";
                    for (size_t i = 0; i < op.inputs.size(); ++i)
                        out << "    " << result << ".data[" << i << "] = "
                            << value_name(op.inputs[i]) << ";\n";
                } else if (op.kind == MirOpKind::ArrayGet) {
                    TypeId borrowed = values.at(op.inputs[0]);
                    TypeId array{};
                    for (const auto& item : program.borrow_types)
                        if (item.type == borrowed) { array = item.base; break; }
                    out << "    " << result << " = " << c_type(array, program) << "_get("
                        << value_name(op.inputs[0]) << ", " << value_name(op.inputs[1])
                        << ", " << line << ");\n";
                } else if (op.kind == MirOpKind::ArraySet) {
                    TypeId borrowed = values.at(op.inputs[0]);
                    TypeId array{};
                    for (const auto& item : program.borrow_types)
                        if (item.type == borrowed) { array = item.base; break; }
                    out << "    " << c_type(array, program) << "_set("
                        << value_name(op.inputs[0]) << ", " << value_name(op.inputs[1])
                        << ", " << value_name(op.inputs[2]) << ", " << line << ");\n"
                        << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::ArrayCall) {
                    TypeId borrowed = values.at(op.inputs[0]);
                    TypeId array{};
                    for (const auto& item : program.borrow_types)
                        if (item.type == borrowed) { array = item.base; break; }
                    std::string pointer = value_name(op.inputs[0]);
                    std::string name = c_type(array, program);
                    if (op.arithmetic_op == "len" || op.arithmetic_op == "capacity")
                        out << "    " << result << " = " << pointer << "->"
                            << (op.arithmetic_op == "len" ? "length" : "capacity") << ";\n";
                    else if (op.arithmetic_op == "clone")
                        out << "    " << result << " = " << name << "_clone(" << pointer
                            << ", " << line << ");\n";
                    else if (op.arithmetic_op == "pop")
                        out << "    " << result << " = " << name << "_pop(" << pointer << ");\n";
                    else if (op.arithmetic_op == "sort")
                        out << "    " << name << "_sort(" << pointer << ");\n"
                               "    " << result << " = 0;\n";
                    else {
                        out << "    " << name << "_" << op.arithmetic_op << "(" << pointer
                            << ", " << value_name(op.inputs[1]) << ", " << line << ");\n"
                            << "    " << result << " = 0;\n";
                    }
                } else if (op.kind == MirOpKind::MapCall) {
                    if (op.arithmetic_op == "new") {
                        out << "    " << result << " = (" << c_type(op.type, program)
                            << "){NULL, NULL, 0, 0, NULL, 0, 0};\n";
                    } else {
                        TypeId borrowed = values.at(op.inputs[0]);
                        TypeId map_type{};
                        for (const auto& item : program.borrow_types)
                            if (item.type == borrowed) { map_type = item.base; break; }
                        std::string pointer = value_name(op.inputs[0]);
                        std::string name = c_type(map_type, program);
                        if (op.arithmetic_op == "len")
                            out << "    " << result << " = " << pointer << "->length;\n";
                        else if (op.arithmetic_op == "contains")
                            out << "    " << result << " = (uint8_t)(" << name << "_find(" << pointer
                                << ", " << value_name(op.inputs[1]) << ") != SIZE_MAX ? 1U : 0U);\n";
                        else if (op.arithmetic_op == "get")
                            out << "    " << result << " = " << name << "_get(" << pointer << ", "
                                << value_name(op.inputs[1]) << ", " << line << ");\n";
                        else if (op.arithmetic_op == "insert")
                            out << "    " << result << " = " << name << "_insert(" << pointer << ", "
                                << value_name(op.inputs[1]) << ", " << value_name(op.inputs[2])
                                << ", " << line << ");\n";
                        else if (op.arithmetic_op == "remove")
                            out << "    " << result << " = " << name << "_remove(" << pointer << ", "
                                << value_name(op.inputs[1]) << ");\n";
                        else if (op.arithmetic_op == "keys")
                            out << "    " << result << " = " << name << "_keys(" << pointer << ", "
                                << line << ");\n";
                        else if (op.arithmetic_op == "clone")
                            out << "    " << result << " = " << name << "_clone(" << pointer << ", "
                                << line << ");\n";
                        else if (op.arithmetic_op == "clear")
                            out << "    " << name << "_clear(" << pointer << ");\n"
                                << "    " << result << " = 0;\n";
                    }
                }
            }
            const auto& term = block.terminator;
            if (term.kind == MirTerminatorKind::Return) {
                out << "    return " << value_name(term.value) << ";\n";
            } else if (term.kind == MirTerminatorKind::Jump) {
                edge_assignments(term.true_target, term.true_arguments);
            } else if (term.kind == MirTerminatorKind::Branch) {
                out << "    if (" << value_name(term.value) << ") {\n";
                edge_assignments(term.true_target, term.true_arguments);
                out << "    } else {\n";
                edge_assignments(term.false_target, term.false_arguments);
                out << "    }\n";
            } else if (term.kind == MirTerminatorKind::Trap) {
                int line = source_line ? source_line(term.origin.span) :
                    static_cast<int>(source.line_column(term.origin.span.start).line);
                out << "    l001_panic(" << line << ", (const unsigned char*)"
                    << bytes_c(term.message) << ", " << term.message.size() << ");\n";
            }
        }
        out << "}\n";
        sections.function_definitions.emplace_back(function.symbol, body.str());
    }
    auto public_record_name = [&](const HirRecordLayout& rec) -> std::string {
        std::string_view raw = rec.name;
        if (!raw.starts_with("l001m_")) return std::string(raw);
        raw.remove_prefix(6);
        size_t sep = raw.find('_');
        if (sep == std::string_view::npos) return std::string(rec.name);
        auto decode_hex = [](std::string_view hex) -> std::string {
            if (hex.size() % 2 != 0) return {};
            auto val = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                return -1;
            };
            std::string decoded;
            for (size_t i = 0; i < hex.size(); i += 2) {
                int hi = val(hex[i]), lo = val(hex[i + 1]);
                if (hi < 0 || lo < 0) return {};
                char ch = static_cast<char>((hi << 4) | lo);
                decoded.push_back(ch == '.' ? '_' : ch);
            }
            return decoded;
        };
        std::string mod = decode_hex(raw.substr(0, sep));
        std::string sym = decode_hex(raw.substr(sep + 1));
        if (mod.empty() || sym.empty()) return std::string(rec.name);
        return mod + "_" + sym;
    };
    auto find_record = [&](TypeId type) -> const HirRecordLayout* {
        for (const auto& rec : program.records)
            if (rec.type == type) return &rec;
        return nullptr;
    };
    std::vector<const HirRecordLayout*> exported_records;
    std::set<TypeId> exported_record_seen;
    bool exported_uses_slices = false;
    auto collect_export_type = [&](TypeId type) {
        if (ffi_slice_type(type)) { exported_uses_slices = true; return; }
        if (const auto* rec = find_record(type)) {
            if (exported_record_seen.insert(rec->type).second) exported_records.push_back(rec);
        }
    };
    for (const auto& function : program.functions) {
        if (!function.exported_c) continue;
        collect_export_type(function.result_type);
        for (const auto& p : function.parameters) collect_export_type(p.type);
    }
    auto public_c_type = [&](TypeId type, bool is_result) -> std::string {
        if (is_result && type == scalar_id(ScalarType::Unit)) return "void";
        if (auto slice = ffi_slice_type(type)) return *slice;
        if (const auto* rec = find_record(type)) return public_record_name(*rec);
        return c_type(type, program);
    };
    std::ostringstream api_macro;
    api_macro << "#ifndef L001_API\n"
              << "#if defined(_WIN32)\n"
              << "#if defined(L001_BUILDING_SHARED)\n"
              << "#define L001_API __declspec(dllexport)\n"
              << "#else\n"
              << "#define L001_API\n"
              << "#endif\n"
              << "#elif defined(__GNUC__) || defined(__clang__)\n"
              << "#define L001_API __attribute__((visibility(\"default\")))\n"
              << "#else\n"
              << "#define L001_API\n"
              << "#endif\n"
              << "#endif\n";
    std::ostringstream record_defs;
    for (const auto* rec : exported_records) {
        std::string pname = public_record_name(*rec);
        record_defs << "#ifndef L001_PUBLIC_RECORD_" << pname << "_DEFINED\n"
                    << "#define L001_PUBLIC_RECORD_" << pname << "_DEFINED\n"
                    << "typedef struct " << pname << " {\n";
        for (const auto& field : rec->fields)
            record_defs << "    " << c_type(field.type, program) << " " << field.name << ";\n";
        record_defs << "} " << pname << ";\n#endif\n";
    }
    std::ostringstream hdr;
    hdr << "/* Generated by L001, a RavenFrostStudios project. */\n"
        << "/* Public C17 header for L001 export \"C\" declarations. */\n"
        << "#ifndef L001_EXPORT_HEADER_H\n#define L001_EXPORT_HEADER_H\n\n"
        << "#include <stddef.h>\n#include <stdint.h>\n#include <stdbool.h>\n\n"
        << api_macro.str() << "\n"
        << "#ifdef __cplusplus\nextern \"C\" {\n#endif\n\n";
    if (exported_uses_slices) {
        hdr << "#ifndef L001_SLICE_TYPES_DEFINED\n#define L001_SLICE_TYPES_DEFINED\n"
            << "typedef struct { const uint8_t *data; size_t length; } l001_slice_const_bool;\n"
            << "typedef struct { uint8_t *data; size_t length; } l001_slice_mut_bool;\n"
            << "typedef struct { const int8_t *data; size_t length; } l001_slice_const_i8;\n"
            << "typedef struct { int8_t *data; size_t length; } l001_slice_mut_i8;\n"
            << "typedef struct { const int16_t *data; size_t length; } l001_slice_const_i16;\n"
            << "typedef struct { int16_t *data; size_t length; } l001_slice_mut_i16;\n"
            << "typedef struct { const int32_t *data; size_t length; } l001_slice_const_i32;\n"
            << "typedef struct { int32_t *data; size_t length; } l001_slice_mut_i32;\n"
            << "typedef struct { const int64_t *data; size_t length; } l001_slice_const_i64;\n"
            << "typedef struct { int64_t *data; size_t length; } l001_slice_mut_i64;\n"
            << "typedef struct { const uint8_t *data; size_t length; } l001_slice_const_u8;\n"
            << "typedef struct { uint8_t *data; size_t length; } l001_slice_mut_u8;\n"
            << "typedef struct { const uint16_t *data; size_t length; } l001_slice_const_u16;\n"
            << "typedef struct { uint16_t *data; size_t length; } l001_slice_mut_u16;\n"
            << "typedef struct { const uint32_t *data; size_t length; } l001_slice_const_u32;\n"
            << "typedef struct { uint32_t *data; size_t length; } l001_slice_mut_u32;\n"
            << "typedef struct { const uint64_t *data; size_t length; } l001_slice_const_u64;\n"
            << "typedef struct { uint64_t *data; size_t length; } l001_slice_mut_u64;\n"
            << "typedef struct { const size_t *data; size_t length; } l001_slice_const_usize;\n"
            << "typedef struct { size_t *data; size_t length; } l001_slice_mut_usize;\n"
            << "typedef struct { const float *data; size_t length; } l001_slice_const_f32;\n"
            << "typedef struct { float *data; size_t length; } l001_slice_mut_f32;\n"
            << "typedef struct { const double *data; size_t length; } l001_slice_const_f64;\n"
            << "typedef struct { double *data; size_t length; } l001_slice_mut_f64;\n"
            << "#endif\n\n";
    }
    if (!exported_records.empty()) hdr << record_defs.str() << "\n";
    std::ostringstream wrappers;
    bool has_exports = false;
    for (const auto& function : program.functions) {
        if (!function.exported_c) continue;
        if (!has_exports) {
            wrappers << api_macro.str() << record_defs.str();
            has_exports = true;
        }
        std::string ret_c = public_c_type(function.result_type, true);
        std::ostringstream proto;
        proto << "L001_API " << ret_c << " " << function.name << "(";
        if (function.parameters.empty()) proto << "void";
        for (size_t i = 0; i < function.parameters.size(); ++i) {
            if (i) proto << ", ";
            proto << public_c_type(function.parameters[i].type, false)
                  << " " << function.parameters[i].name;
        }
        proto << ")";
        hdr << proto.str() << ";\n";
        wrappers << proto.str() << " {\n";
        int fn_line = source_line ? source_line(function.origin.span) :
            static_cast<int>(source.line_column(function.origin.span.start).line);
        std::vector<std::string> call_args;
        for (size_t i = 0; i < function.parameters.size(); ++i) {
            const auto& p = function.parameters[i];
            if (ffi_slice_type(p.type)) {
                TypeId arr_type{};
                for (const auto& b : program.borrow_types)
                    if (b.type == p.type) { arr_type = b.base; break; }
                const auto* arr = arrays.at(arr_type);
                std::string elem_c = c_type(arr->element, program);
                std::string arr_c = c_type(arr_type, program);
                std::string tmp_name = "l001_exp_arr_" + std::to_string(i);
                wrappers << "    if (!" << p.name << ".data && " << p.name << ".length > 0) l001_trap(" << fn_line << ");\n"
                         << "    " << arr_c << " " << tmp_name << " = { (" << elem_c << "*)"
                         << p.name << ".data, " << p.name << ".length, " << p.name << ".length };\n";
                call_args.push_back("&" + tmp_name);
            } else if (const auto* rec = find_record(p.type)) {
                std::string tmp_name = "l001_exp_rec_" + std::to_string(i);
                wrappers << "    " << c_type(p.type, program) << " " << tmp_name << ";\n";
                for (const auto& field : rec->fields)
                    wrappers << "    " << tmp_name << "." << field_name(field.name)
                             << " = " << p.name << "." << field.name << ";\n";
                call_args.push_back(tmp_name);
            } else {
                call_args.push_back(p.name);
            }
        }
        std::ostringstream call;
        call << function_name(function.name) << "(";
        for (size_t i = 0; i < call_args.size(); ++i) {
            if (i) call << ", ";
            call << call_args[i];
        }
        call << ")";
        if (function.result_type == scalar_id(ScalarType::Unit)) {
            wrappers << "    (void)" << call.str() << ";\n";
        } else if (const auto* rec = find_record(function.result_type)) {
            wrappers << "    " << c_type(function.result_type, program) << " l001_exp_res = " << call.str() << ";\n"
                     << "    " << ret_c << " l001_exp_out;\n";
            for (const auto& field : rec->fields)
                wrappers << "    l001_exp_out." << field.name << " = l001_exp_res." << field_name(field.name) << ";\n";
            wrappers << "    return l001_exp_out;\n";
        } else {
            wrappers << "    return " << call.str() << ";\n";
        }
        wrappers << "}\n";
    }
    hdr << "\n#ifdef __cplusplus\n}\n#endif\n\n#endif\n";
    sections.c_header = hdr.str();

    std::string io_mock_global = uses_io_mock ? "l001_io_mock_state *l001_active_io_mock = NULL;\n" : "";
    if (entry_mode == CEntryMode::TestRunner) {
        std::ostringstream runner;
        runner << "int l001_process_argc = 0;\n"
               << "char **l001_process_argv = NULL;\n"
               << io_mock_global
               << wrappers.str()
               << "int main(int argc, char **argv) {\n"
               << "#ifdef _WIN32\n"
               << "    if (_setmode(_fileno(stdout), _O_BINARY) == -1 ||\n"
               << "        _setmode(_fileno(stderr), _O_BINARY) == -1) exit(103);\n"
               << "#endif\n"
               << "    l001_process_argc = 0;\n"
               << "    l001_process_argv = NULL;\n"
               << "    if (argc != 2) return 2;\n"
               << "    char *endp = NULL;\n"
               << "    long idx = strtol(argv[1], &endp, 10);\n"
               << "    if (!endp || *endp != '\\0' || idx < 0) return 2;\n"
               << "    switch (idx) {\n";
        size_t test_idx = 0;
        for (const auto& function : program.functions) {
            if (!function.is_test) continue;
            runner << "    case " << test_idx++ << ": (void)" << function_name(function.name)
                   << "(); return 0;\n";
        }
        runner << "    default: return 2;\n    }\n}\n";
        sections.entry_adapter = runner.str();
    } else if (entry_mode == CEntryMode::Library) {
        sections.entry_adapter = "int l001_process_argc = 0;\n"
            "char **l001_process_argv = NULL;\n" + io_mock_global + wrappers.str();
    } else {
        sections.entry_adapter = "int l001_process_argc = 0;\n"
            "char **l001_process_argv = NULL;\n" + io_mock_global + wrappers.str() +
            "int main(int argc, char **argv) {\n"
            "#ifdef _WIN32\n"
            "    if (_setmode(_fileno(stdout), _O_BINARY) == -1 ||\n"
            "        _setmode(_fileno(stderr), _O_BINARY) == -1) exit(103);\n"
            "#endif\n"
            "    l001_process_argc = argc > 0 ? argc - 1 : 0;\n"
            "    l001_process_argv = argc > 0 ? argv + 1 : argv;\n"
            "    return (int)l001_fn_main();\n}\n";
    }
    return sections;
}

std::string emit_mir_c(const MirProgram& program, const SourceSnapshot& source,
                       bool library_mode, CEntryMode entry_mode) {
    auto sections = emit_mir_c_sections(program, source, false, {}, library_mode, entry_mode);
    std::string generated = sections.runtime_header + sections.prototypes;
    for (const auto& [symbol, definition] : sections.function_definitions) {
        (void)symbol;
        generated += definition;
    }
    return generated + sections.entry_adapter;
}

std::string emit_mir_c_header(const MirProgram& program, const SourceSnapshot& source) {
    auto sections = emit_mir_c_sections(program, source, false, {}, true, CEntryMode::Library);
    return sections.c_header;
}

} // namespace l001
