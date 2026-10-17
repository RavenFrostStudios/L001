// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include "metadata.hpp"
#include "mir.hpp"

#include <cstddef>
#include <string>

namespace l001 {

enum class InspectionKind { Symbol, Callers, Layout, Cost };

struct InspectionRequest {
    InspectionKind kind = InspectionKind::Symbol;
    std::string query;
    size_t depth = 0;
    size_t max_items = 8;
    bool include_body = false;
    size_t max_body_bytes = 16384;
    int metadata_version = 1;
};

struct InspectionOutput {
    int status = 0;
    std::string code;
    std::string message;
    std::string json;
};

InspectionOutput inspect_checked(const InspectionRequest& request,
                                 const SymbolMetadata& metadata,
                                 const SourceSnapshot& source,
                                 const Cst& syntax,
                                 const SemanticModel& semantic,
                                 const MirProgram& mir,
                                 const ModuleBundle* bundle);

std::string dump_mir(const MirProgram& mir);

} // namespace l001
