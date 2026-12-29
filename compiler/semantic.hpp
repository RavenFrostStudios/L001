// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include "parser.hpp"
#include "source.hpp"

#include <compare>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace l001 {

struct FileId { uint64_t value = 0; auto operator<=>(const FileId&) const = default; };
struct ModuleId { uint64_t value = 0; auto operator<=>(const ModuleId&) const = default; };
struct SymbolId { uint64_t value = 0; auto operator<=>(const SymbolId&) const = default; };
struct TypeId { uint64_t value = 0; auto operator<=>(const TypeId&) const = default; };
struct NodeId { uint32_t value = 0; auto operator<=>(const NodeId&) const = default; };

// HIR kinds deliberately do not carry token spelling or trivia. The values map
// one-to-one to syntax kinds while the semantic fields live only in HirNode.
enum class HirKind {
    File = static_cast<int>(CstKind::File), Module = static_cast<int>(CstKind::Module),
    Import = static_cast<int>(CstKind::Import), Function = static_cast<int>(CstKind::Function),
    ExternFunction = static_cast<int>(CstKind::ExternFunction), Test = static_cast<int>(CstKind::Test), Record = static_cast<int>(CstKind::Record),
    Enum = static_cast<int>(CstKind::Enum), Constant = static_cast<int>(CstKind::Constant),
    Field = static_cast<int>(CstKind::Field), Variant = static_cast<int>(CstKind::Variant),
    Parameter = static_cast<int>(CstKind::Parameter), Type = static_cast<int>(CstKind::Type),
    Effects = static_cast<int>(CstKind::Effects), Block = static_cast<int>(CstKind::Block),
    Binding = static_cast<int>(CstKind::Binding), Assignment = static_cast<int>(CstKind::Assignment),
    Return = static_cast<int>(CstKind::Return), IfStatement = static_cast<int>(CstKind::IfStatement),
    While = static_cast<int>(CstKind::While), For = static_cast<int>(CstKind::For),
    Match = static_cast<int>(CstKind::Match), MatchArm = static_cast<int>(CstKind::MatchArm),
    Break = static_cast<int>(CstKind::Break), Continue = static_cast<int>(CstKind::Continue),
    ExpressionStatement = static_cast<int>(CstKind::ExpressionStatement),
    Pattern = static_cast<int>(CstKind::Pattern), IfExpression = static_cast<int>(CstKind::IfExpression),
    MatchExpression = static_cast<int>(CstKind::MatchExpression),
    ArrayExpression = static_cast<int>(CstKind::ArrayExpression),
    RecordExpression = static_cast<int>(CstKind::RecordExpression),
    Call = static_cast<int>(CstKind::Call), Index = static_cast<int>(CstKind::Index),
    FieldAccess = static_cast<int>(CstKind::FieldAccess), Try = static_cast<int>(CstKind::Try),
    Unary = static_cast<int>(CstKind::Unary), Binary = static_cast<int>(CstKind::Binary),
    Literal = static_cast<int>(CstKind::Literal), Name = static_cast<int>(CstKind::Name),
    Group = static_cast<int>(CstKind::Group)
};

enum class OwnershipMode { Unknown, Copy, Owned, SharedBorrow, MutableBorrow, Moved };

struct SourceOrigin {
    FileId file;
    Span span;
    size_t syntax_node = 0;
    uint64_t document_hash = 0;
    std::optional<NodeId> synthetic_from;
    std::string synthetic_pass;
};

struct SpecificationSlots {
    std::vector<std::string> preconditions;
    std::vector<std::string> postconditions;
    std::vector<std::string> invariants;
};

struct HirNode {
    NodeId id;
    HirKind kind;
    SourceOrigin origin;
    std::vector<NodeId> children;
    std::string name;
    std::optional<TypeId> type;
    std::optional<SymbolId> resolved_symbol;
    OwnershipMode ownership = OwnershipMode::Unknown;
    std::vector<std::string> declared_effects;
    std::vector<std::string> inferred_effects;
    bool local_allocates = false;
    bool local_mutates = false;
    bool local_traps = false;
    bool ffi_trust_boundary = false;
    bool exported_c = false;
    SpecificationSlots specifications;
    std::string verification_status = "not_requested";
};

struct HirDeclaration {
    SymbolId symbol;
    NodeId node;
    std::string qualified_name;
    std::vector<SymbolId> parameters;
};

struct ScalarConstant {
    TypeId type;
    int64_t signed_integer = 0;
    uint64_t unsigned_integer = 0;
    double floating = 0;
    bool boolean = false;
};

struct HirRecordField {
    std::string name;
    TypeId type;
    SourceOrigin origin;
};

struct HirRecordLayout {
    SymbolId symbol;
    TypeId type;
    std::string name;
    SourceOrigin origin;
    std::vector<HirRecordField> fields;
    bool copy = false;
    bool requires_cleanup = false;
};

struct HirEnumVariant {
    std::string name;
    std::vector<TypeId> payload;
    SourceOrigin origin;
};

struct HirEnumLayout {
    SymbolId symbol;
    TypeId type;
    std::string name;
    SourceOrigin origin;
    std::vector<HirEnumVariant> variants;
    bool copy = false;
    bool builtin = false;
    bool requires_cleanup = false;
};

struct HirArrayLayout {
    TypeId type;
    TypeId element;
    std::string name;
    SourceOrigin origin;
};

struct HirMapLayout {
    TypeId type;
    TypeId key;
    TypeId value;
    std::string name;
    SourceOrigin origin;
};

class SemanticModel {
public:
    static SemanticModel build(const SourceSnapshot& source, const Cst& syntax);
    void analyze_effects(const Cst& syntax);

    FileId file_id() const { return file_; }
    ModuleId module_id() const { return module_; }
    uint64_t document_hash() const { return document_hash_; }
    const std::string& module_name() const { return module_name_; }
    const std::vector<HirNode>& nodes() const { return nodes_; }
    const std::vector<HirDeclaration>& declarations() const { return declarations_; }
    const HirNode& node(NodeId id) const;
    const SourceOrigin& origin(NodeId id) const { return node(id).origin; }
    std::optional<SymbolId> function_symbol(std::string_view name) const;
    std::optional<SymbolId> constant_symbol(std::string_view name) const;
    const HirRecordLayout* record_layout(std::string_view name) const;
    const HirRecordLayout* record_layout(TypeId type) const;
    const std::map<std::string, HirRecordLayout>& records() const { return records_; }
    void mark_record_copy(std::string_view name);
    void mark_record_owned(std::string_view name);
    const HirEnumLayout* enum_layout(std::string_view name) const;
    const HirEnumLayout* enum_layout(TypeId type) const;
    const std::map<std::string, HirEnumLayout>& enums() const { return enums_; }
    const HirArrayLayout* array_layout(std::string_view name) const;
    const HirArrayLayout* array_layout(TypeId type) const;
    const std::map<std::string, HirArrayLayout>& arrays() const { return arrays_; }
    TypeId register_array(std::string element_name, TypeId element, SourceOrigin origin);
    const HirMapLayout* map_layout(std::string_view name) const;
    const HirMapLayout* map_layout(TypeId type) const;
    const std::map<std::string, HirMapLayout>& maps() const { return maps_; }
    TypeId register_map(std::string key_name, TypeId key, std::string value_name, TypeId value, SourceOrigin origin);
    void mark_enum_copy(std::string_view name);
    void mark_enum_owned(std::string_view name);
    SymbolId bind_pattern(Span use, TypeId type, std::string_view name);
    void set_constant_value(SymbolId symbol, ScalarConstant value);
    std::optional<ScalarConstant> constant_value(SymbolId symbol) const;
    std::optional<SymbolId> parameter_symbol(SymbolId function, std::string_view name) const;
    std::optional<SymbolId> local_symbol(SymbolId function, std::string_view name) const;
    std::optional<SymbolId> binding_symbol(Span use) const;
    std::optional<SymbolId> loop_symbol(Span use) const;
    std::optional<SymbolId> resolve_function(std::string_view name, Span use);
    std::optional<SymbolId> resolve_parameter(SymbolId function, std::string_view name, Span use);
    std::optional<SymbolId> resolve_value(SymbolId function, std::string_view name, Span use);
    void resolve_value_symbol(SymbolId symbol, Span use);
    void annotate_type(Span use, HirKind kind, TypeId type, OwnershipMode mode);
    void annotate_intrinsic(Span use, std::string name, TypeId type);
    void annotate_text_literal(Span use, std::string decoded);
    void annotate_pattern(Span use, TypeId type, std::string value);
    std::string dump() const;

    static TypeId intern_type(std::string_view canonical);
    static uint64_t fingerprint(const SourceSnapshot& source);

private:
    FileId file_;
    ModuleId module_;
    uint64_t document_hash_ = 0;
    std::string module_name_;
    std::vector<HirNode> nodes_;
    std::vector<HirDeclaration> declarations_;
    std::map<std::string, SymbolId> functions_;
    std::map<std::string, SymbolId> constants_;
    std::map<std::string, HirRecordLayout> records_;
    std::map<std::string, HirEnumLayout> enums_;
    std::map<std::string, HirArrayLayout> arrays_;
    std::map<std::string, HirMapLayout> maps_;
    std::map<SymbolId, ScalarConstant> constant_values_;
    std::map<SymbolId, std::map<std::string, SymbolId>> parameters_;
    std::map<SymbolId, std::map<std::string, SymbolId>> locals_;

    HirNode* find_use(Span use, HirKind kind);
};

} // namespace l001
