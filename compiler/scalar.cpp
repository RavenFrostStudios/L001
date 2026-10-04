// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "scalar.hpp"

#include <limits>
#include <stdexcept>

namespace l001 {
namespace {

constexpr ScalarType all_scalars[] = {
    ScalarType::Unit, ScalarType::Bool,
    ScalarType::I8, ScalarType::I16, ScalarType::I32, ScalarType::I64,
    ScalarType::U8, ScalarType::U16, ScalarType::U32, ScalarType::U64,
    ScalarType::USize, ScalarType::F32, ScalarType::F64
};

} // namespace

std::string_view scalar_name(ScalarType type) {
    switch (type) {
    case ScalarType::Unit: return "Unit";
    case ScalarType::Bool: return "Bool";
    case ScalarType::I8: return "I8";
    case ScalarType::I16: return "I16";
    case ScalarType::I32: return "I32";
    case ScalarType::I64: return "I64";
    case ScalarType::U8: return "U8";
    case ScalarType::U16: return "U16";
    case ScalarType::U32: return "U32";
    case ScalarType::U64: return "U64";
    case ScalarType::USize: return "USize";
    case ScalarType::F32: return "F32";
    case ScalarType::F64: return "F64";
    }
    throw std::logic_error("unknown scalar type");
}

std::string_view scalar_c_type(ScalarType type) {
    switch (type) {
    case ScalarType::Unit: return "uint8_t";
    case ScalarType::Bool: return "_Bool";
    case ScalarType::I8: return "int8_t";
    case ScalarType::I16: return "int16_t";
    case ScalarType::I32: return "int32_t";
    case ScalarType::I64: return "int64_t";
    case ScalarType::U8: return "uint8_t";
    case ScalarType::U16: return "uint16_t";
    case ScalarType::U32: return "uint32_t";
    case ScalarType::U64: return "uint64_t";
    case ScalarType::USize: return "size_t";
    case ScalarType::F32: return "float";
    case ScalarType::F64: return "double";
    }
    throw std::logic_error("unknown scalar type");
}

std::optional<ScalarType> scalar_from_name(std::string_view name) {
    for (auto type : all_scalars) if (scalar_name(type) == name) return type;
    return std::nullopt;
}

TypeId scalar_id(ScalarType type) { return SemanticModel::intern_type(scalar_name(type)); }

std::optional<ScalarType> scalar_from_id(TypeId id) {
    for (auto type : all_scalars) if (scalar_id(type) == id) return type;
    return std::nullopt;
}

bool integer_type(ScalarType type) {
    return type == ScalarType::I8 || type == ScalarType::I16 ||
           type == ScalarType::I32 || type == ScalarType::I64 ||
           type == ScalarType::U8 || type == ScalarType::U16 ||
           type == ScalarType::U32 || type == ScalarType::U64 || type == ScalarType::USize;
}

bool floating_type(ScalarType type) {
    return type == ScalarType::F32 || type == ScalarType::F64;
}

bool signed_integer_type(ScalarType type) {
    return type == ScalarType::I8 || type == ScalarType::I16 ||
           type == ScalarType::I32 || type == ScalarType::I64;
}

unsigned integer_width(ScalarType type) {
    switch (type) {
    case ScalarType::I8: case ScalarType::U8: return 8;
    case ScalarType::I16: case ScalarType::U16: return 16;
    case ScalarType::I32: case ScalarType::U32: return 32;
    case ScalarType::I64: case ScalarType::U64: case ScalarType::USize: return 64;
    default: throw std::logic_error("non-integer has no width");
    }
}

uint64_t integer_literal_max(ScalarType type) {
    unsigned bits = integer_width(type);
    if (signed_integer_type(type)) return (uint64_t{1} << (bits - 1)) - 1;
    if (bits == 64) return std::numeric_limits<uint64_t>::max();
    return (uint64_t{1} << bits) - 1;
}

} // namespace l001
