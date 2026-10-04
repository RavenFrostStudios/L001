// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>

namespace l001 {

struct EditError : std::runtime_error {
    std::string code;
    EditError(std::string error_code, std::string message)
        : std::runtime_error(std::move(message)), code(std::move(error_code)) {}
};

struct EditRequest {
    std::string document;
    std::string expected_hash;
    std::string symbol;
    std::string replacement;
    bool apply = false;
};

EditRequest parse_edit_request(std::string_view json);

// The callback permits deterministic race tests immediately before the final comparison.
void atomic_compare_replace(
    const std::filesystem::path& target, std::string_view expected,
    std::string_view replacement,
    const std::map<std::filesystem::path, std::string>& checked_sources,
    const std::function<void()>& before_compare = {});

} // namespace l001
