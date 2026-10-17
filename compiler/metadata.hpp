// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include "modules.hpp"
#include "semantic.hpp"

#include <optional>
#include <map>
#include <string>
#include <vector>

namespace l001 {

struct MetadataParameter {
    std::string name;
    std::string type;
    std::string ownership;
};

struct MetadataCallee {
    std::string qualified_name;
    std::optional<SymbolId> symbol;
};

struct MetadataConstant {
    std::string type;
    std::optional<std::string> value;
};

struct MetadataSummary {
    std::string kind;
    std::string qualified_name;
    SymbolId symbol;
    FileId file;
    std::string source_file;
    Span source_span;
    LineColumn start_position{1, 1};
    LineColumn end_position{1, 1};
    std::string document_hash;
    std::string source_hash;
    std::string interface_hash;
    std::optional<std::string> body_hash;
    bool is_public = false;
    std::string signature;
    std::vector<MetadataParameter> parameters;
    std::string return_type;
    std::string ownership;
    std::vector<std::string> declared_effects;
    std::vector<std::string> inferred_effects;
    std::vector<MetadataCallee> callees;
    std::vector<std::string> referenced_types;
    bool local_allocates = false;
    bool local_mutates = false;
    bool local_traps = false;
    SpecificationSlots specifications;
    std::string check_status = "not_run";
    std::string test_status = "not_run";
    std::string proof_status = "not_requested";
    std::optional<MetadataConstant> constant;
};

struct SymbolMetadata {
    static constexpr int schema_version = 1;
    std::vector<std::pair<std::string, std::string>> module_interfaces;
    std::vector<MetadataSummary> functions;
    std::vector<MetadataSummary> types;
    std::vector<MetadataSummary> constants;
    std::map<SymbolId, std::pair<std::string, SymbolId>> checked_symbol_map;
    std::string to_json(int version = 1) const;
};

std::string metadata_summary_json(const MetadataSummary& item, int version = 1);

SymbolMetadata build_symbol_metadata(const SourceSnapshot& source, const Cst& syntax,
                                     const SemanticModel& semantic, bool checked);
SymbolMetadata build_project_metadata(const ModuleBundle& bundle,
                                      const std::filesystem::path& entry,
                                      const SourceSnapshot& linked_source,
                                      const Cst& linked_syntax,
                                      const SemanticModel& linked_semantic);

} // namespace l001
