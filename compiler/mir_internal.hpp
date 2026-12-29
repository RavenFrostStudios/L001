// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.
#pragma once

#include "builtins.hpp"
#include "mir.hpp"
#include "scalar.hpp"

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace l001::mir_detail {

inline TypeId i32_type() { return scalar_id(ScalarType::I32); }
inline TypeId i64_type() { return scalar_id(ScalarType::I64); }
inline TypeId bool_type() { return scalar_id(ScalarType::Bool); }
inline TypeId text_type() { return SemanticModel::intern_type("Text"); }
inline TypeId file_type() { return SemanticModel::intern_type("File"); }
inline TypeId io_mock_type() { return SemanticModel::intern_type("IoMock"); }
inline TypeId tensor_type() { return SemanticModel::intern_type("Tensor"); }
inline TypeId json_type() { return SemanticModel::intern_type("Json"); }
inline TypeId numeric_error_type() { return SemanticModel::intern_type("NumericError"); }

inline bool integer_mir_type(TypeId type) {
    auto scalar = scalar_from_id(type);
    return scalar && integer_type(*scalar);
}

inline bool floating_mir_type(TypeId type) {
    auto scalar = scalar_from_id(type);
    return scalar && floating_type(*scalar);
}

inline uint64_t max_positive(TypeId type) {
    auto scalar = scalar_from_id(type);
    if (!scalar || !integer_type(*scalar)) throw std::logic_error("MIR expected integer type");
    return integer_literal_max(*scalar);
}

inline std::optional<TypeId> numeric_result_target(const MirProgram& program, TypeId type) {
    for (const auto& layout : program.enums) {
        if (layout.type != type || layout.variants.size() != 2 ||
            layout.variants[0].name != "Ok" || layout.variants[1].name != "Err" ||
            layout.variants[0].payload.size() != 1 || layout.variants[1].payload.size() != 1 ||
            layout.variants[1].payload[0] != numeric_error_type() ||
            !integer_mir_type(layout.variants[0].payload[0])) continue;
        return layout.variants[0].payload[0];
    }
    return std::nullopt;
}

inline std::string_view binary_helper(std::string_view op) {
    if (op == "+") return "add";
    if (op == "-") return "sub";
    if (op == "*") return "mul";
    if (op == "/") return "div";
    if (op == "%") return "mod";
    return {};
}

inline bool checked_binary(std::string_view op) {
    return !binary_helper(op).empty() || op == "<<" || op == ">>";
}

inline bool bitwise_binary(std::string_view op) {
    return op == "&" || op == "|" || op == "^";
}

inline bool comparison_op(std::string_view op) {
    return op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=";
}

inline std::string suffix(TypeId type) {
    auto scalar = scalar_from_id(type);
    if (!scalar || (!integer_type(*scalar) && !floating_type(*scalar)))
        throw std::logic_error("C emitter received unsupported numeric type");
    std::string name(scalar_name(*scalar));
    for (char& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return name;
}

} // namespace l001::mir_detail
