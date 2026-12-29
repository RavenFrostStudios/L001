// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include "semantic.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace l001 {

struct BlockId { uint32_t value = 0; auto operator<=>(const BlockId&) const = default; };
struct ValueId { uint32_t value = 0; auto operator<=>(const ValueId&) const = default; };

enum class MirOpKind { Constant, ParameterLoad, Copy, Move, Own, Drop, DropValue, Borrow, Deref, StoreRef, FieldBorrow, IndexBorrow,
                       Check, Assert, Unary, Binary, Compare, Call, Wrap, Convert, Text, Console, Process, Env, Path, Fs, IoMock, Tensor, Json, Math,
                       NumParse, NumConvert, NumFormat,
                       ArrayConstruct, ArrayGet, ArraySet, ArrayCall, MapCall,
                       RecordConstruct, RecordField, EnumConstruct, EnumTag, EnumPayload };
enum class MirTerminatorKind { None, Return, Jump, Branch, Trap };

struct MirParameter {
    SymbolId symbol;
    std::string name;
    TypeId type;
    SourceOrigin origin;
};

struct MirBlockParameter {
    ValueId value;
    TypeId type;
    SourceOrigin origin;
};

struct MirOperation {
    MirOpKind kind = MirOpKind::Constant;
    ValueId result;
    TypeId type;
    SourceOrigin origin;
    std::vector<ValueId> inputs;
    std::string arithmetic_op;
    SymbolId callee;
    SymbolId owner;
    size_t parameter_index = 0;
    uint64_t magnitude = 0;
    bool minimum_literal = false;
    bool negative_literal = false;
    std::string float_spelling;
    std::string text_bytes;
    std::vector<std::string> field_names;
    std::string field_name;
};

struct MirTerminator {
    MirTerminatorKind kind = MirTerminatorKind::None;
    SourceOrigin origin;
    ValueId value;
    BlockId true_target;
    BlockId false_target;
    std::vector<ValueId> true_arguments;
    std::vector<ValueId> false_arguments;
    std::string message;
};

struct MirBlock {
    BlockId id;
    std::vector<MirBlockParameter> parameters;
    std::vector<MirOperation> operations;
    MirTerminator terminator;
};

struct MirFunction {
    SymbolId symbol;
    std::string name;
    TypeId result_type;
    SourceOrigin origin;
    bool external = false;
    bool exported_c = false;
    bool is_test = false;
    std::string test_name;
    std::vector<MirParameter> parameters;
    struct Owner { SymbolId symbol; TypeId type; SourceOrigin origin; bool parameter = false; };
    std::vector<Owner> owners;
    BlockId entry;
    std::vector<MirBlock> blocks;
};

struct MirBorrowType { TypeId type; TypeId base; bool mutable_borrow; };

struct MirLayoutField {
    std::string name;
    size_t offset = 0;
    bool operator==(const MirLayoutField&) const = default;
};

struct MirVariantLayout {
    std::string name;
    size_t size = 0;
    size_t alignment = 0;
    std::vector<size_t> payload_offsets;
    bool operator==(const MirVariantLayout&) const = default;
};

enum class MirLayoutKind { Record, Enum, Array, Map };

struct MirTypeLayout {
    TypeId type;
    MirLayoutKind kind = MirLayoutKind::Record;
    size_t size = 0;
    size_t alignment = 0;
    size_t tag_offset = 0;
    size_t payload_offset = 0;
    std::vector<MirLayoutField> fields;
    std::vector<MirVariantLayout> variants;
    bool operator==(const MirTypeLayout&) const = default;
};

struct MirProgram {
    FileId file;
    uint64_t document_hash = 0;
    size_t source_bytes = 0;
    std::vector<MirFunction> functions;
    std::vector<HirRecordLayout> records;
    std::vector<HirEnumLayout> enums;
    std::vector<HirArrayLayout> arrays;
    std::vector<HirMapLayout> maps = {};
    std::vector<MirBorrowType> borrow_types = {};
    std::vector<MirTypeLayout> type_layouts = {};
    std::string target_layout_model = "c17-pointer64-align8-v1";
};

struct MirVerificationError : std::runtime_error {
    std::string code;
    SourceOrigin origin;
    MirVerificationError(std::string code, std::string message, SourceOrigin origin);
};

struct MirCEmission {
    std::string runtime_header;
    std::string prototypes;
    std::vector<std::pair<SymbolId, std::string>> function_definitions;
    std::string entry_adapter;
    std::string c_header;
};

enum class CEntryMode { Executable, Library, TestRunner };

MirProgram lower_m0_mir(const SemanticModel& semantic, const SourceSnapshot& source);
std::vector<MirTypeLayout> compute_mir_layouts(const MirProgram& program);
std::optional<std::pair<size_t, size_t>> mir_builtin_dimensions(TypeId type);
void verify_mir(const MirProgram& program);
std::string emit_mir_c(const MirProgram& program, const SourceSnapshot& source,
                       bool library_mode = false, CEntryMode entry_mode = CEntryMode::Executable);
std::string emit_mir_c_header(const MirProgram& program, const SourceSnapshot& source);
MirCEmission emit_mir_c_sections(const MirProgram& program, const SourceSnapshot& source,
                                  bool external_linkage,
                                  std::function<int(Span)> source_line = {},
                                  bool library_mode = false,
                                  CEntryMode entry_mode = CEntryMode::Executable);

} // namespace l001
