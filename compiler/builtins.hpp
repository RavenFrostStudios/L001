// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.
#pragma once

#include "semantic.hpp"

#include <array>
#include <cstddef>
#include <string_view>

namespace l001 {

struct BuiltinHandleSpec {
    std::string_view name;
    std::string_view c_type;
    size_t size;
    size_t alignment;
    bool cloneable;
};

// Single source of truth for compiler-managed owned opaque handle types.
inline constexpr std::array<BuiltinHandleSpec, 4> kBuiltinHandles = {{
    {"File",   "l001_file",    16, 8, false},
    {"Tensor", "l001_tensor",   8, 8, false},
    {"Json",   "l001_json",     8, 8, true},
    {"IoMock", "l001_io_mock",  8, 8, false},
}};

inline const BuiltinHandleSpec* find_builtin_handle(std::string_view name) {
    for (const auto& spec : kBuiltinHandles)
        if (spec.name == name) return &spec;
    return nullptr;
}

inline const BuiltinHandleSpec* find_builtin_handle(TypeId id) {
    for (const auto& spec : kBuiltinHandles)
        if (SemanticModel::intern_type(spec.name) == id) return &spec;
    return nullptr;
}

inline bool is_builtin_handle(std::string_view name) {
    return find_builtin_handle(name) != nullptr;
}

inline bool is_builtin_handle(TypeId id) {
    return find_builtin_handle(id) != nullptr;
}

// Single source of truth for built-in Copy enums whose match patterns require
// qualified variant names (EnumName.Variant).
inline constexpr std::array<std::string_view, 5> kQualifiedBuiltinEnums = {
    "NumericError",
    "Utf8Error",
    "TensorError",
    "JsonError",
    "JsonKind",
};

inline bool is_qualified_builtin_enum(std::string_view name) {
    for (std::string_view candidate : kQualifiedBuiltinEnums)
        if (candidate == name) return true;
    return false;
}

} // namespace l001
