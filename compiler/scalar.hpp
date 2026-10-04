// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include "semantic.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace l001 {

enum class ScalarType { Unit, Bool, I8, I16, I32, I64, U8, U16, U32, U64, USize, F32, F64 };

std::optional<ScalarType> scalar_from_name(std::string_view name);
std::optional<ScalarType> scalar_from_id(TypeId id);
std::string_view scalar_name(ScalarType type);
std::string_view scalar_c_type(ScalarType type);
TypeId scalar_id(ScalarType type);
bool integer_type(ScalarType type);
bool floating_type(ScalarType type);
bool signed_integer_type(ScalarType type);
unsigned integer_width(ScalarType type);
uint64_t integer_literal_max(ScalarType type);

} // namespace l001
