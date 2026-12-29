// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "mir_internal.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace l001 {
namespace {
using namespace mir_detail;

[[noreturn]] void invalid(std::string code, std::string message, SourceOrigin origin) {
    throw MirVerificationError(std::move(code), std::move(message), std::move(origin));
}

void verify_origin(const MirProgram& program, const SourceOrigin& origin) {
    if (origin.file != program.file || origin.document_hash != program.document_hash ||
        origin.span.start > origin.span.end || origin.span.end > program.source_bytes)
        invalid("L001-MIR-008", "invalid MIR source origin", origin);
    if (origin.synthetic_from && (origin.synthetic_from->value == 0 || origin.synthetic_pass.empty()))
        invalid("L001-MIR-008", "synthetic MIR origin lacks pass or source node", origin);
}

} // namespace

MirVerificationError::MirVerificationError(std::string error_code, std::string message, SourceOrigin at)
    : std::runtime_error(error_code + ": " + message), code(std::move(error_code)), origin(std::move(at)) {}

std::optional<std::pair<size_t, size_t>> mir_builtin_dimensions(TypeId type) {
    if (auto scalar = scalar_from_id(type)) {
        switch (*scalar) {
        case ScalarType::Unit: case ScalarType::Bool:
        case ScalarType::I8: case ScalarType::U8: return std::pair<size_t, size_t>{1, 1};
        case ScalarType::I16: case ScalarType::U16: return std::pair<size_t, size_t>{2, 2};
        case ScalarType::I32: case ScalarType::U32:
        case ScalarType::F32: return std::pair<size_t, size_t>{4, 4};
        case ScalarType::I64: case ScalarType::U64:
        case ScalarType::USize: case ScalarType::F64:
            return std::pair<size_t, size_t>{8, 8};
        }
    }
    if (type == text_type()) return std::pair<size_t, size_t>{24, 8};
    if (const auto* h = find_builtin_handle(type))
        return std::pair<size_t, size_t>{h->size, h->alignment};
    return std::nullopt;
}

std::vector<MirTypeLayout> compute_mir_layouts(const MirProgram& program) {
    std::map<TypeId, const HirRecordLayout*> records;
    std::map<TypeId, const HirEnumLayout*> enums;
    std::map<TypeId, const HirArrayLayout*> arrays;
    std::map<TypeId, const HirMapLayout*> maps;
    for (const auto& item : program.records) records.emplace(item.type, &item);
    for (const auto& item : program.enums) enums.emplace(item.type, &item);
    for (const auto& item : program.arrays) arrays.emplace(item.type, &item);
    for (const auto& item : program.maps) maps.emplace(item.type, &item);
    std::map<TypeId, MirTypeLayout> computed;
    std::set<TypeId> visiting;
    auto checked_add = [](size_t left, size_t right, SourceOrigin origin) {
        if (right > std::numeric_limits<size_t>::max() - left)
            invalid("L001-MIR-010", "target layout size overflow", origin);
        return left + right;
    };
    auto align_up = [&](size_t value, size_t alignment, SourceOrigin origin) {
        if (!alignment) invalid("L001-MIR-010", "zero target alignment", origin);
        size_t padding = (alignment - value % alignment) % alignment;
        return checked_add(value, padding, origin);
    };
    std::function<std::pair<size_t, size_t>(TypeId)> dimensions =
        [&](TypeId type) -> std::pair<size_t, size_t> {
        if (auto basic = mir_builtin_dimensions(type)) return *basic;
        if (auto found = computed.find(type); found != computed.end())
            return {found->second.size, found->second.alignment};
        SourceOrigin origin = records.contains(type) ? records.at(type)->origin :
                              enums.contains(type) ? enums.at(type)->origin :
                              arrays.contains(type) ? arrays.at(type)->origin :
                              maps.contains(type) ? maps.at(type)->origin : SourceOrigin{};
        if (!records.contains(type) && !enums.contains(type) && !arrays.contains(type) && !maps.contains(type))
            invalid("L001-MIR-007", "unsupported aggregate layout type", origin);
        if (!visiting.insert(type).second)
            invalid("L001-MIR-007", "recursive aggregate layout", origin);
        MirTypeLayout layout;
        layout.type = type;
        if (records.contains(type)) {
            layout.kind = MirLayoutKind::Record;
            size_t cursor = 0;
            layout.alignment = 1;
            for (const auto& field : records.at(type)->fields) {
                auto [size, alignment] = dimensions(field.type);
                cursor = align_up(cursor, alignment, field.origin);
                layout.fields.push_back({field.name, cursor});
                cursor = checked_add(cursor, size, field.origin);
                layout.alignment = std::max(layout.alignment, alignment);
            }
            layout.size = align_up(std::max<size_t>(cursor, 1), layout.alignment, origin);
        } else if (arrays.contains(type)) {
            const auto& array = *arrays.at(type);
            dimensions(array.element);
            layout.kind = MirLayoutKind::Array;
            layout.size = 24;
            layout.alignment = 8;
            layout.fields = {{"data", 0}, {"length", 8}, {"capacity", 16}};
        } else if (maps.contains(type)) {
            const auto& map = *maps.at(type);
            dimensions(map.key);
            dimensions(map.value);
            layout.kind = MirLayoutKind::Map;
            layout.size = 56;
            layout.alignment = 8;
            layout.fields = {{"keys", 0}, {"values", 8}, {"length", 16}, {"capacity", 24},
                             {"buckets", 32}, {"bucket_capacity", 40}, {"bucket_used", 48}};
        } else {
            layout.kind = MirLayoutKind::Enum;
            layout.alignment = 4;
            size_t union_size = 1;
            size_t union_alignment = 1;
            for (const auto& variant : enums.at(type)->variants) {
                MirVariantLayout item;
                item.name = variant.name;
                item.alignment = 1;
                size_t cursor = 0;
                for (TypeId payload : variant.payload) {
                    auto [size, alignment] = dimensions(payload);
                    cursor = align_up(cursor, alignment, variant.origin);
                    item.payload_offsets.push_back(cursor);
                    cursor = checked_add(cursor, size, variant.origin);
                    item.alignment = std::max(item.alignment, alignment);
                }
                item.size = align_up(std::max<size_t>(cursor, 1), item.alignment, variant.origin);
                union_size = std::max(union_size, item.size);
                union_alignment = std::max(union_alignment, item.alignment);
                layout.variants.push_back(std::move(item));
            }
            union_size = align_up(union_size, union_alignment, origin);
            layout.payload_offset = align_up(4, union_alignment, origin);
            layout.alignment = std::max<size_t>(4, union_alignment);
            layout.size = align_up(checked_add(layout.payload_offset, union_size, origin),
                                   layout.alignment, origin);
        }
        visiting.erase(type);
        auto [found, inserted] = computed.emplace(type, std::move(layout));
        (void)inserted;
        return {found->second.size, found->second.alignment};
    };
    for (const auto& item : program.records) dimensions(item.type);
    for (const auto& item : program.enums) dimensions(item.type);
    for (const auto& item : program.arrays) dimensions(item.type);
    for (const auto& item : program.maps) dimensions(item.type);
    std::vector<MirTypeLayout> result;
    for (const auto& [type, layout] : computed) { (void)type; result.push_back(layout); }
    return result;
}

void verify_mir(const MirProgram& program) {
    std::map<TypeId, const HirRecordLayout*> layouts;
    std::map<TypeId, const HirEnumLayout*> enum_layouts;
    std::map<TypeId, const HirArrayLayout*> arrays;
    std::map<TypeId, const HirMapLayout*> maps;
    std::map<TypeId, MirBorrowType> borrows;
    for (const auto& borrow : program.borrow_types)
        if (borrow.type.value == 0 || borrow.base.value == 0 || borrow.type == borrow.base ||
            !borrows.emplace(borrow.type, borrow).second)
            invalid("L001-MIR-007", "invalid borrow type", {});
    for (const auto& record : program.records) {
        verify_origin(program, record.origin);
        if (record.symbol.value == 0 || record.type.value == 0 ||
            scalar_from_id(record.type) || record.type == text_type() ||
            record.copy == record.requires_cleanup ||
            !layouts.emplace(record.type, &record).second)
            invalid("L001-MIR-007", "invalid or duplicate record layout", record.origin);
    }
    for (const auto& enumeration : program.enums) {
        verify_origin(program, enumeration.origin);
        if (enumeration.symbol.value == 0 || enumeration.type.value == 0 ||
            scalar_from_id(enumeration.type) || layouts.contains(enumeration.type) ||
            enumeration.copy == enumeration.requires_cleanup || enumeration.variants.empty() ||
            enumeration.variants.size() > UINT32_MAX ||
            !enum_layouts.emplace(enumeration.type, &enumeration).second)
            invalid("L001-MIR-007", "invalid or duplicate enum layout", enumeration.origin);
    }
    for (const auto& array : program.arrays) {
        verify_origin(program, array.origin);
        if (!array.type.value || !array.element.value || array.type == array.element ||
            array.type != SemanticModel::intern_type(array.name) ||
            !arrays.emplace(array.type, &array).second || layouts.contains(array.type) ||
            enum_layouts.contains(array.type) || scalar_from_id(array.type))
            invalid("L001-MIR-007", "invalid or duplicate array layout", array.origin);
    }
    for (const auto& map : program.maps) {
        verify_origin(program, map.origin);
        if (!map.type.value || !map.key.value || !map.value.value ||
            map.type == map.key || map.type == map.value ||
            map.type != SemanticModel::intern_type(map.name) ||
            !maps.emplace(map.type, &map).second || layouts.contains(map.type) ||
            enum_layouts.contains(map.type) || arrays.contains(map.type) ||
            scalar_from_id(map.type))
            invalid("L001-MIR-007", "invalid or duplicate map layout", map.origin);
    }
    auto valid_type = [&](TypeId type) {
        return scalar_from_id(type).has_value() || type == text_type() ||
               is_builtin_handle(type) || layouts.contains(type) ||
               enum_layouts.contains(type) || arrays.contains(type) || maps.contains(type) ||
               borrows.contains(type);
    };
    auto owned_type = [&](TypeId type) {
        if (type == text_type() || is_builtin_handle(type)) return true;
        if (arrays.contains(type) || maps.contains(type)) return true;
        if (auto record = layouts.find(type); record != layouts.end()) return !record->second->copy;
        if (auto enumeration = enum_layouts.find(type); enumeration != enum_layouts.end())
            return !enumeration->second->copy;
        return false;
    };
    for (const auto& [id, borrow] : borrows) {
        (void)id;
        if (borrows.contains(borrow.base) || !valid_type(borrow.base))
            invalid("L001-MIR-007", "invalid borrow referent", {});
    }
    for (const auto& [id, array] : arrays) {
        (void)id;
        if (!valid_type(array->element) || borrows.contains(array->element))
            invalid("L001-MIR-007", "invalid array element type", array->origin);
    }
    for (const auto& [id, map] : maps) {
        (void)id;
        auto key_scalar = scalar_from_id(map->key);
        bool valid_key = map->key == text_type() ||
            (key_scalar && (*key_scalar == ScalarType::Bool || integer_type(*key_scalar)));
        if (!valid_key || !valid_type(map->value) || borrows.contains(map->value))
            invalid("L001-MIR-007", "invalid map key or value type", map->origin);
    }
    for (const auto& record : program.records) {
        std::set<std::string> fields;
        for (const auto& field : record.fields) {
            verify_origin(program, field.origin);
            if (!fields.insert(field.name).second || !valid_type(field.type) ||
                borrows.contains(field.type))
                invalid("L001-MIR-007", "invalid record field layout", field.origin);
        }
    }
    for (const auto& enumeration : program.enums) {
        std::set<std::string> variants;
        for (const auto& variant : enumeration.variants) {
            verify_origin(program, variant.origin);
            if (!variants.insert(variant.name).second)
                invalid("L001-MIR-007", "duplicate enum variant", variant.origin);
            for (TypeId payload : variant.payload)
                if (!valid_type(payload) || borrows.contains(payload))
                    invalid("L001-MIR-007", "invalid enum payload type", variant.origin);
        }
    }
    std::map<TypeId, unsigned> visit_state;
    std::function<void(TypeId)> visit = [&](TypeId type) {
        if (visit_state[type] == 1)
            invalid("L001-MIR-007", "recursive aggregate layout",
                    layouts.contains(type) ? layouts.at(type)->origin :
                    enum_layouts.contains(type) ? enum_layouts.at(type)->origin :
                    arrays.contains(type) ? arrays.at(type)->origin : maps.at(type)->origin);
        if (visit_state[type] == 2) return;
        visit_state[type] = 1;
        auto is_agg = [&](TypeId t) {
            return layouts.contains(t) || enum_layouts.contains(t) ||
                   arrays.contains(t) || maps.contains(t);
        };
        if (arrays.contains(type)) {
            TypeId element = arrays.at(type)->element;
            if (is_agg(element)) visit(element);
        } else if (maps.contains(type)) {
            TypeId val = maps.at(type)->value;
            if (is_agg(val)) visit(val);
        } else if (layouts.contains(type)) {
            for (const auto& field : layouts.at(type)->fields)
                if (is_agg(field.type)) visit(field.type);
        } else {
            for (const auto& variant : enum_layouts.at(type)->variants)
                for (TypeId payload : variant.payload)
                    if (is_agg(payload)) visit(payload);
        }
        visit_state[type] = 2;
    };
    for (const auto& [type, ignored] : layouts) { (void)ignored; visit(type); }
    for (const auto& [type, ignored] : enum_layouts) { (void)ignored; visit(type); }
    for (const auto& [type, ignored] : arrays) { (void)ignored; visit(type); }
    for (const auto& [type, ignored] : maps) { (void)ignored; visit(type); }
    std::map<SymbolId, const MirFunction*> signatures;
    for (const auto& function : program.functions) {
        verify_origin(program, function.origin);
        if (!valid_type(function.result_type) || borrows.contains(function.result_type))
            invalid("L001-MIR-007", "unsupported function result type", function.origin);
        if (function.symbol.value == 0 || !signatures.emplace(function.symbol, &function).second)
            invalid("L001-MIR-001", "duplicate or missing function symbol", function.origin);
        if (function.external || function.exported_c) {
            auto ffi_type = [&](TypeId type, bool result) {
                if (auto scalar = scalar_from_id(type)) return result || *scalar != ScalarType::Unit;
                if (!result) {
                    if (auto borrow = borrows.find(type); borrow != borrows.end()) {
                        if (function.exported_c && borrow->second.mutable_borrow) return false;
                        if (auto array = arrays.find(borrow->second.base); array != arrays.end()) {
                            auto element = scalar_from_id(array->second->element);
                            return element.has_value() && *element != ScalarType::Unit;
                        }
                        return false;
                    }
                }
                auto record = layouts.find(type);
                if (record == layouts.end() || !record->second->copy || record->second->fields.empty())
                    return false;
                for (const auto& field : record->second->fields) {
                    auto scalar = scalar_from_id(field.type);
                    if (!scalar || *scalar == ScalarType::Unit) return false;
                }
                return true;
            };
            if (!ffi_type(function.result_type, true) ||
                (function.external && (!function.owners.empty() || !function.blocks.empty() ||
                                       function.entry.value != 0)))
                invalid("L001-MIR-011", "unsafe extern C signature or body", function.origin);
            for (const auto& parameter : function.parameters) {
                verify_origin(program, parameter.origin);
                if (!ffi_type(parameter.type, false))
                    invalid("L001-MIR-011", "unsafe extern C parameter", parameter.origin);
            }
        }
    }
    for (const auto& function : program.functions) {
        if (function.external) continue;
        std::map<SymbolId, MirFunction::Owner> owners;
        for (const auto& owner : function.owners) {
            verify_origin(program, owner.origin);
            if (!owner.symbol.value || !owned_type(owner.type) ||
                !owners.emplace(owner.symbol, owner).second)
                invalid("L001-MIR-009", "invalid or duplicate ownership slot", owner.origin);
            auto parameter = std::find_if(function.parameters.begin(), function.parameters.end(),
                [&](const MirParameter& item) { return item.symbol == owner.symbol; });
            if (owner.parameter != (parameter != function.parameters.end()) ||
                (owner.parameter && parameter->type != owner.type))
                invalid("L001-MIR-009", "ownership slot parameter mismatch", owner.origin);
        }
        for (const auto& parameter : function.parameters)
            if (owned_type(parameter.type) && !owners.contains(parameter.symbol))
                invalid("L001-MIR-009", "owned parameter lacks ownership slot", parameter.origin);
        std::map<BlockId, const MirBlock*> blocks;
        for (const auto& block : function.blocks) {
            if (block.id.value == 0 || !blocks.emplace(block.id, &block).second)
                invalid("L001-MIR-002", "duplicate or missing block ID", function.origin);
        }
        if (!blocks.contains(function.entry))
            invalid("L001-MIR-003", "entry block does not exist", function.origin);
        if (!blocks.at(function.entry)->parameters.empty())
            invalid("L001-MIR-004", "entry block cannot require edge arguments", function.origin);
        for (const auto& parameter : function.parameters) {
            verify_origin(program, parameter.origin);
            if (!valid_type(parameter.type))
                invalid("L001-MIR-007", "unsupported parameter type", parameter.origin);
        }

        std::set<ValueId> definitions;
        for (const auto& block : function.blocks) {
            std::map<ValueId, TypeId> available;
            for (const auto& parameter : block.parameters) {
                verify_origin(program, parameter.origin);
                if (!valid_type(parameter.type) || parameter.value.value == 0 ||
                    !definitions.insert(parameter.value).second)
                    invalid("L001-MIR-005", "duplicate or zero value definition", parameter.origin);
                available.emplace(parameter.value, parameter.type);
            }
            const MirOperation* pending_check = nullptr;
            for (const auto& op : block.operations) {
                verify_origin(program, op.origin);
                for (ValueId input : op.inputs)
                    if (!available.contains(input))
                        invalid("L001-MIR-006", "operation loads unavailable value", op.origin);
                if (op.kind == MirOpKind::Check) {
                    bool conversion = op.arithmetic_op == "convert";
                    if (pending_check || op.result.value != 0 || !integer_mir_type(op.type) ||
                        !op.origin.synthetic_from || op.origin.synthetic_pass.empty() ||
                        (op.inputs.size() != 1 && op.inputs.size() != 2) ||
                        (op.inputs.size() == 1 ? op.arithmetic_op != "-" && !conversion :
                         !checked_binary(op.arithmetic_op)))
                        invalid("L001-MIR-007", "invalid arithmetic check", op.origin);
                    for (ValueId input : op.inputs)
                        if ((conversion ? !integer_mir_type(available.at(input)) &&
                                          !floating_mir_type(available.at(input)) : available.at(input) != op.type))
                            invalid("L001-MIR-007", "arithmetic check type mismatch", op.origin);
                    pending_check = &op;
                    continue;
                }
                if (pending_check) {
                    bool guarded = op.kind == MirOpKind::Unary || op.kind == MirOpKind::Binary ||
                                   op.kind == MirOpKind::Convert;
                    if (!guarded || (op.kind == MirOpKind::Convert ? pending_check->arithmetic_op != "convert" :
                         op.arithmetic_op != pending_check->arithmetic_op) ||
                        op.inputs != pending_check->inputs || op.type != pending_check->type)
                        invalid("L001-MIR-007", "arithmetic check does not guard next operation", op.origin);
                    pending_check = nullptr;
                } else if ((op.kind == MirOpKind::Unary && op.arithmetic_op == "-" &&
                            integer_mir_type(op.type)) ||
                           (op.kind == MirOpKind::Binary && checked_binary(op.arithmetic_op) &&
                            integer_mir_type(op.type)) ||
                           op.kind == MirOpKind::Convert) {
                    invalid("L001-MIR-007", "unchecked arithmetic operation", op.origin);
                }
                if (op.result.value == 0 || !definitions.insert(op.result).second)
                    invalid("L001-MIR-005", "duplicate or zero value definition", op.origin);
                switch (op.kind) {
                case MirOpKind::Constant: {
                    if (op.type == text_type()) {
                        if (!op.inputs.empty() || op.minimum_literal || op.negative_literal ||
                            op.magnitude != 0 || !op.float_spelling.empty())
                            invalid("L001-MIR-007", "invalid Text literal", op.origin);
                        break;
                    }
                    auto scalar = scalar_from_id(op.type);
                    if (!op.inputs.empty() || !scalar || (op.minimum_literal && op.negative_literal))
                        invalid("L001-MIR-007", "invalid scalar constant", op.origin);
                    if (floating_type(*scalar)) {
                        long double parsed = 0;
                        auto result = std::from_chars(op.float_spelling.data(),
                            op.float_spelling.data() + op.float_spelling.size(), parsed,
                            std::chars_format::general);
                        if (op.minimum_literal || op.negative_literal || op.magnitude != 0 ||
                            result.ec != std::errc{} ||
                            result.ptr != op.float_spelling.data() + op.float_spelling.size() ||
                            !std::isfinite(parsed))
                            invalid("L001-MIR-007", "invalid floating constant", op.origin);
                        long double maximum = *scalar == ScalarType::F32 ?
                            std::numeric_limits<float>::max() : std::numeric_limits<double>::max();
                        if (std::fabs(parsed) > maximum || (parsed != 0 &&
                            (*scalar == ScalarType::F32 ? static_cast<long double>(static_cast<float>(parsed)) == 0 :
                                                          static_cast<long double>(static_cast<double>(parsed)) == 0)))
                            invalid("L001-MIR-007", "floating constant exceeds type", op.origin);
                    } else if (*scalar == ScalarType::Unit || *scalar == ScalarType::Bool) {
                        if (op.minimum_literal || op.negative_literal ||
                            op.magnitude > (*scalar == ScalarType::Bool ? 1U : 0U))
                            invalid("L001-MIR-007", "invalid Bool or Unit constant", op.origin);
                    } else if (op.minimum_literal) {
                        if (!signed_integer_type(*scalar) || op.magnitude != 0)
                            invalid("L001-MIR-007", "invalid minimum integer constant", op.origin);
                    } else if ((op.negative_literal && !signed_integer_type(*scalar)) ||
                               op.magnitude > max_positive(op.type)) {
                        invalid("L001-MIR-007", "integer constant exceeds type", op.origin);
                    }
                    break;
                }
                case MirOpKind::ParameterLoad:
                    if (!op.inputs.empty() || op.parameter_index >= function.parameters.size() ||
                        op.type != function.parameters[op.parameter_index].type)
                        invalid("L001-MIR-007", "parameter load type/index mismatch", op.origin);
                    break;
                case MirOpKind::Copy:
                    if (op.inputs.size() != 1 || available.at(op.inputs[0]) != op.type)
                        invalid("L001-MIR-007", "local transfer type mismatch", op.origin);
                    if (op.owner.value)
                        invalid("L001-MIR-009", "copy cannot change ownership", op.origin);
                    break;
                case MirOpKind::Move:
                    if (op.inputs.size() != 1 || available.at(op.inputs[0]) != op.type ||
                        (owned_type(op.type) ? !owners.contains(op.owner) ||
                                                owners.at(op.owner).type != op.type : op.owner.value != 0))
                        invalid("L001-MIR-009", "move ownership mismatch", op.origin);
                    break;
                case MirOpKind::Own:
                case MirOpKind::Drop:
                    if (op.type != scalar_id(ScalarType::Unit) || op.inputs.size() != 1 ||
                        !owners.contains(op.owner) ||
                        available.at(op.inputs[0]) != owners.at(op.owner).type)
                        invalid("L001-MIR-009", "owner operation type mismatch", op.origin);
                    break;
                case MirOpKind::DropValue:
                    if (op.type != scalar_id(ScalarType::Unit) || op.inputs.size() != 1 ||
                        op.owner.value || !owned_type(available.at(op.inputs[0])))
                        invalid("L001-MIR-009", "drop value requires an owned input", op.origin);
                    break;
                case MirOpKind::Borrow:
                    if (op.inputs.size() != 1 || !borrows.contains(op.type) ||
                        (available.at(op.inputs[0]) != borrows.at(op.type).base &&
                         !(borrows.contains(available.at(op.inputs[0])) &&
                           borrows.at(available.at(op.inputs[0])).base == borrows.at(op.type).base &&
                           !borrows.at(op.type).mutable_borrow)))
                        invalid("L001-MIR-007", "borrow referent type mismatch", op.origin);
                    break;
                case MirOpKind::Deref:
                    if (op.inputs.size() != 1 || !borrows.contains(available.at(op.inputs[0])) ||
                        borrows.at(available.at(op.inputs[0])).base != op.type)
                        invalid("L001-MIR-007", "dereference type mismatch", op.origin);
                    break;
                case MirOpKind::StoreRef:
                    if (op.inputs.size() != 2 || op.type != scalar_id(ScalarType::Unit) ||
                        !borrows.contains(available.at(op.inputs[0])) ||
                        !borrows.at(available.at(op.inputs[0])).mutable_borrow ||
                        borrows.at(available.at(op.inputs[0])).base != available.at(op.inputs[1]))
                        invalid("L001-MIR-007", "mutable borrow store mismatch", op.origin);
                    break;
                case MirOpKind::FieldBorrow: {
                    if (op.inputs.size() != 1 || !borrows.contains(op.type) ||
                        !borrows.contains(available.at(op.inputs[0])) ||
                        (borrows.at(op.type).mutable_borrow &&
                         !borrows.at(available.at(op.inputs[0])).mutable_borrow))
                        invalid("L001-MIR-007", "field borrow requires compatible record reference", op.origin);
                    auto layout = layouts.find(borrows.at(available.at(op.inputs[0])).base);
                    if (layout == layouts.end())
                        invalid("L001-MIR-007", "field borrow base is not a record", op.origin);
                    auto field = std::find_if(layout->second->fields.begin(), layout->second->fields.end(),
                        [&](const HirRecordField& candidate) { return candidate.name == op.field_name; });
                    if (field == layout->second->fields.end() || field->type != borrows.at(op.type).base)
                        invalid("L001-MIR-007", "field borrow type mismatch", op.origin);
                    break;
                }
                case MirOpKind::IndexBorrow: {
                    if (op.inputs.size() != 2 || !borrows.contains(op.type) ||
                        !borrows.contains(available.at(op.inputs[0])) ||
                        available.at(op.inputs[1]) != scalar_id(ScalarType::USize) ||
                        (borrows.at(op.type).mutable_borrow &&
                         !borrows.at(available.at(op.inputs[0])).mutable_borrow))
                        invalid("L001-MIR-007", "index borrow requires compatible array reference and USize", op.origin);
                    auto array = arrays.find(borrows.at(available.at(op.inputs[0])).base);
                    if (array == arrays.end() || array->second->element != borrows.at(op.type).base)
                        invalid("L001-MIR-007", "index borrow element type mismatch", op.origin);
                    break;
                }
                case MirOpKind::Unary:
                case MirOpKind::Binary:
                    if (op.kind == MirOpKind::Unary && op.arithmetic_op == "!") {
                        if (op.type != bool_type() || op.inputs.size() != 1 ||
                            available.at(op.inputs[0]) != bool_type())
                            invalid("L001-MIR-007", "invalid Bool negation", op.origin);
                        break;
                    }
                    if ((!integer_mir_type(op.type) && !floating_mir_type(op.type)) || op.inputs.size() !=
                        (op.kind == MirOpKind::Unary ? 1U : 2U))
                        invalid("L001-MIR-007", "arithmetic arity/type mismatch", op.origin);
                    if ((op.kind == MirOpKind::Unary && op.arithmetic_op != "-" &&
                         (op.arithmetic_op != "~" || floating_mir_type(op.type))) ||
                        (op.kind == MirOpKind::Binary &&
                         (floating_mir_type(op.type) ?
                          op.arithmetic_op != "+" && op.arithmetic_op != "-" &&
                          op.arithmetic_op != "*" && op.arithmetic_op != "/" :
                          !checked_binary(op.arithmetic_op) && !bitwise_binary(op.arithmetic_op))))
                        invalid("L001-MIR-007", "unknown arithmetic operator", op.origin);
                    if ((op.arithmetic_op == "~" || bitwise_binary(op.arithmetic_op) ||
                         op.arithmetic_op == "<<" || op.arithmetic_op == ">>") &&
                        signed_integer_type(*scalar_from_id(op.type)))
                        invalid("L001-MIR-007", "bitwise operator requires unsigned type", op.origin);
                    for (ValueId input : op.inputs)
                        if (available.at(input) != op.type)
                            invalid("L001-MIR-007", "arithmetic operand type mismatch", op.origin);
                    break;
                case MirOpKind::Compare: {
                    if (op.type != bool_type() || op.inputs.size() != 2 || !comparison_op(op.arithmetic_op))
                        invalid("L001-MIR-007", "invalid comparison", op.origin);
                    TypeId operand = available.at(op.inputs[0]);
                    auto scalar = scalar_from_id(operand);
                    if (!scalar || available.at(op.inputs[1]) != operand ||
                        (!integer_type(*scalar) && !floating_type(*scalar) &&
                         !(*scalar == ScalarType::Bool &&
                           (op.arithmetic_op == "==" || op.arithmetic_op == "!="))))
                        invalid("L001-MIR-007", "comparison operand mismatch", op.origin);
                    break;
                }
                case MirOpKind::Assert: {
                    TypeId borrowed_text = SemanticModel::intern_type("&Text");
                    if (op.type != scalar_id(ScalarType::Unit) || op.inputs.size() != 2 ||
                        available.at(op.inputs[0]) != scalar_id(ScalarType::Bool) ||
                        available.at(op.inputs[1]) != borrowed_text ||
                        !borrows.contains(borrowed_text) ||
                        borrows.at(borrowed_text).base != text_type() ||
                        borrows.at(borrowed_text).mutable_borrow)
                        invalid("L001-MIR-007", "invalid std.test.assert operation", op.origin);
                    break;
                }
                case MirOpKind::Wrap:
                    if (!integer_mir_type(op.type) || op.inputs.size() != 2 ||
                        (op.arithmetic_op != "wrapping_add" && op.arithmetic_op != "wrapping_sub" &&
                         op.arithmetic_op != "wrapping_mul") ||
                        available.at(op.inputs[0]) != op.type || available.at(op.inputs[1]) != op.type)
                        invalid("L001-MIR-007", "invalid wrapping operation", op.origin);
                    break;
                case MirOpKind::Convert:
                    if (!integer_mir_type(op.type) || op.inputs.size() != 1 ||
                        (!integer_mir_type(available.at(op.inputs[0])) &&
                         !floating_mir_type(available.at(op.inputs[0]))) ||
                        op.arithmetic_op != "to_" + suffix(op.type) + "_or_trap")
                        invalid("L001-MIR-007", "invalid numeric conversion", op.origin);
                    break;
                case MirOpKind::NumParse: {
                    auto target = numeric_result_target(program, op.type);
                    TypeId borrowed_text = SemanticModel::intern_type("&Text");
                    if (!target || op.inputs.size() != 1 ||
                        op.arithmetic_op != "parse_" + suffix(*target) ||
                        available.at(op.inputs[0]) != borrowed_text ||
                        !borrows.contains(borrowed_text) ||
                        borrows.at(borrowed_text).base != text_type() ||
                        borrows.at(borrowed_text).mutable_borrow)
                        invalid("L001-MIR-007", "invalid numeric parse operation", op.origin);
                    break;
                }
                case MirOpKind::NumConvert: {
                    auto target = numeric_result_target(program, op.type);
                    if (!target || op.inputs.size() != 1 ||
                        op.arithmetic_op != "to_" + suffix(*target) ||
                        (!integer_mir_type(available.at(op.inputs[0])) &&
                         !floating_mir_type(available.at(op.inputs[0]))))
                        invalid("L001-MIR-007", "invalid checked numeric conversion", op.origin);
                    break;
                }
                case MirOpKind::NumFormat:
                    if (op.type != text_type() || op.inputs.size() != 1 ||
                        (!integer_mir_type(available.at(op.inputs[0])) &&
                         !floating_mir_type(available.at(op.inputs[0]))) ||
                        op.arithmetic_op != "format_" + suffix(available.at(op.inputs[0])))
                        invalid("L001-MIR-007", "invalid numeric format operation", op.origin);
                    break;
                case MirOpKind::Text: {
                    size_t arity = op.arithmetic_op == "clone" || op.arithmetic_op == "byte_len" ||
                                   op.arithmetic_op == "from_utf8" || op.arithmetic_op == "to_bytes" ||
                                   op.arithmetic_op == "trim" ? 1 :
                                   op.arithmetic_op == "equals" || op.arithmetic_op == "concat" ||
                                   op.arithmetic_op == "starts_with" || op.arithmetic_op == "ends_with" ||
                                   op.arithmetic_op == "contains" || op.arithmetic_op == "split" ||
                                   op.arithmetic_op == "byte_at" ? 2 :
                                   op.arithmetic_op == "find_byte" || op.arithmetic_op == "slice_utf8" ? 3 : 0;
                    TypeId bytes_array = SemanticModel::intern_type("Array<U8>");
                    TypeId text_array = SemanticModel::intern_type("Array<Text>");
                    TypeId result_type = op.arithmetic_op == "from_utf8" || op.arithmetic_op == "slice_utf8" ?
                                         SemanticModel::intern_type("Result<Text,Utf8Error>") :
                                         op.arithmetic_op == "byte_at" ? SemanticModel::intern_type("Option<U8>") :
                                         op.arithmetic_op == "find_byte" ? SemanticModel::intern_type("Option<USize>") :
                                         op.arithmetic_op == "to_bytes" ? bytes_array :
                                         op.arithmetic_op == "split" ? text_array :
                                         op.arithmetic_op == "byte_len" ? scalar_id(ScalarType::USize) :
                                         (op.arithmetic_op == "equals" || op.arithmetic_op == "starts_with" ||
                                          op.arithmetic_op == "ends_with" || op.arithmetic_op == "contains") ?
                                         bool_type() : text_type();
                    TypeId base = op.arithmetic_op == "from_utf8" ? bytes_array : text_type();
                    TypeId borrow = op.arithmetic_op == "from_utf8" ?
                                    SemanticModel::intern_type("&Array<U8>") :
                                    SemanticModel::intern_type("&Text");
                    bool layout_ok = true;
                    if (op.arithmetic_op == "from_utf8")
                        layout_ok = arrays.contains(bytes_array) && enum_layouts.contains(result_type);
                    else if (op.arithmetic_op == "to_bytes")
                        layout_ok = arrays.contains(bytes_array);
                    else if (op.arithmetic_op == "split")
                        layout_ok = arrays.contains(text_array);
                    else if (op.arithmetic_op == "byte_at" || op.arithmetic_op == "find_byte" ||
                             op.arithmetic_op == "slice_utf8")
                        layout_ok = enum_layouts.contains(result_type);
                    if (!arity || op.inputs.size() != arity || op.type != result_type ||
                        !borrows.contains(borrow) || borrows.at(borrow).base != base || !layout_ok)
                        invalid("L001-MIR-007", "invalid Text operation", op.origin);
                    if (op.arithmetic_op == "byte_at") {
                        if (available.at(op.inputs[0]) != borrow ||
                            available.at(op.inputs[1]) != scalar_id(ScalarType::USize))
                            invalid("L001-MIR-007", "Text byte_at requires (&Text, USize)", op.origin);
                    } else if (op.arithmetic_op == "find_byte") {
                        if (available.at(op.inputs[0]) != borrow ||
                            available.at(op.inputs[1]) != scalar_id(ScalarType::U8) ||
                            available.at(op.inputs[2]) != scalar_id(ScalarType::USize))
                            invalid("L001-MIR-007", "Text find_byte requires (&Text, U8, USize)", op.origin);
                    } else if (op.arithmetic_op == "slice_utf8") {
                        if (available.at(op.inputs[0]) != borrow ||
                            available.at(op.inputs[1]) != scalar_id(ScalarType::USize) ||
                            available.at(op.inputs[2]) != scalar_id(ScalarType::USize))
                            invalid("L001-MIR-007", "Text slice_utf8 requires (&Text, USize, USize)", op.origin);
                    } else {
                        for (ValueId input : op.inputs)
                            if (available.at(input) != borrow)
                                invalid("L001-MIR-007", "Text operation requires matching shared borrow", op.origin);
                    }
                    break;
                }
                case MirOpKind::Console: {
                    bool error = op.arithmetic_op.starts_with("eprint_");
                    bool output = op.arithmetic_op.starts_with("print_");
                    std::string kind = error ? op.arithmetic_op.substr(7) :
                                       output ? op.arithmetic_op.substr(6) : std::string();
                    TypeId argument = kind == "i64" ? scalar_id(ScalarType::I64) :
                                      kind == "usize" ? scalar_id(ScalarType::USize) :
                                      kind == "text" ? SemanticModel::intern_type("&Text") : TypeId{};
                    if (!argument.value || op.type != scalar_id(ScalarType::Unit) ||
                        op.inputs.size() != 1 || available.at(op.inputs[0]) != argument)
                        invalid("L001-MIR-007", "invalid console operation", op.origin);
                    break;
                }
                case MirOpKind::Process: {
                    TypeId result = op.arithmetic_op == "arg_count" ? scalar_id(ScalarType::USize) :
                                    op.arithmetic_op == "arg" ?
                                    SemanticModel::intern_type("Option<Text>") : TypeId{};
                    size_t arity = op.arithmetic_op == "arg" ? 1U : 0U;
                    if (!result.value || op.type != result || op.inputs.size() != arity ||
                        (arity && available.at(op.inputs[0]) != scalar_id(ScalarType::USize)) ||
                        (arity && !enum_layouts.contains(result)))
                        invalid("L001-MIR-007", "invalid process operation", op.origin);
                    break;
                }
                case MirOpKind::Env: {
                    bool is_get = op.arithmetic_op == "get";
                    bool is_cwd = op.arithmetic_op == "current_dir";
                    if (!is_get && !is_cwd)
                        invalid("L001-MIR-007", "invalid env operation", op.origin);
                    TypeId expected = is_get ? SemanticModel::intern_type("Option<Text>") :
                                               SemanticModel::intern_type("Result<Text,IoError>");
                    bool args_ok = is_get
                        ? (op.inputs.size() == 1 && available.at(op.inputs[0]) == SemanticModel::intern_type("&Text"))
                        : op.inputs.empty();
                    if (op.type != expected || !enum_layouts.contains(expected) || !args_ok)
                        invalid("L001-MIR-007", "env operation type mismatch", op.origin);
                    break;
                }
                case MirOpKind::Path: {
                    bool is_join = op.arithmetic_op == "join";
                    bool is_abs = op.arithmetic_op == "is_absolute";
                    bool is_opt = op.arithmetic_op == "file_name" || op.arithmetic_op == "parent" ||
                                  op.arithmetic_op == "extension";
                    if (!is_join && !is_abs && !is_opt)
                        invalid("L001-MIR-007", "invalid path operation", op.origin);
                    TypeId ref_text = SemanticModel::intern_type("&Text");
                    TypeId expected = is_join ? text_type() :
                                      is_abs ? bool_type() :
                                      SemanticModel::intern_type("Option<Text>");
                    size_t arity = is_join ? 2U : 1U;
                    bool args_ok = op.inputs.size() == arity;
                    for (size_t i = 0; args_ok && i < arity; ++i)
                        args_ok = available.at(op.inputs[i]) == ref_text;
                    if (op.type != expected || (is_opt && !enum_layouts.contains(expected)) || !args_ok)
                        invalid("L001-MIR-007", "path operation type mismatch", op.origin);
                    break;
                }
                case MirOpKind::Math: {
                    const auto& name = op.arithmetic_op;
                    bool unary = name == "sqrt" || name == "exp" || name == "ln" || name == "cos" ||
                                 name == "sin" || name == "abs" || name == "floor" || name == "ceil";
                    bool binary = name == "pow" || name == "min" || name == "max";
                    bool pred = name == "is_finite";
                    if (!unary && !binary && !pred)
                        invalid("L001-MIR-007", "invalid math operation", op.origin);
                    size_t arity = binary ? 2U : 1U;
                    TypeId expected = pred ? bool_type() : scalar_id(ScalarType::F64);
                    bool args_ok = op.inputs.size() == arity;
                    for (size_t i = 0; args_ok && i < arity; ++i)
                        args_ok = available.at(op.inputs[i]) == scalar_id(ScalarType::F64);
                    if (op.type != expected || !args_ok)
                        invalid("L001-MIR-007", "math operation type mismatch", op.origin);
                    break;
                }
                case MirOpKind::IoMock: {
                    const auto& iop = op.arithmetic_op;
                    TypeId ref_io = SemanticModel::intern_type("&IoMock");
                    TypeId mut_io = SemanticModel::intern_type("&mut IoMock");
                    TypeId ref_text = SemanticModel::intern_type("&Text");
                    TypeId ref_arr_text = SemanticModel::intern_type("&Array<Text>");
                    TypeId opt_text = SemanticModel::intern_type("Option<Text>");
                    bool ok = false;
                    if (iop == "mock_begin") {
                        ok = op.inputs.empty() && op.type == io_mock_type();
                    } else if (iop == "mock_set_file" || iop == "mock_set_env") {
                        ok = op.inputs.size() == 3 && op.type == scalar_id(ScalarType::Unit) &&
                             available.at(op.inputs[0]) == mut_io &&
                             available.at(op.inputs[1]) == ref_text &&
                             available.at(op.inputs[2]) == ref_text;
                    } else if (iop == "mock_set_cwd") {
                        ok = op.inputs.size() == 2 && op.type == scalar_id(ScalarType::Unit) &&
                             available.at(op.inputs[0]) == mut_io &&
                             available.at(op.inputs[1]) == ref_text;
                    } else if (iop == "mock_set_args") {
                        ok = op.inputs.size() == 2 && op.type == scalar_id(ScalarType::Unit) &&
                             available.at(op.inputs[0]) == mut_io &&
                             available.at(op.inputs[1]) == ref_arr_text;
                    } else if (iop == "mock_stdout" || iop == "mock_stderr") {
                        ok = op.inputs.size() == 1 && op.type == text_type() &&
                             available.at(op.inputs[0]) == ref_io;
                    } else if (iop == "mock_get_file") {
                        ok = op.inputs.size() == 2 && op.type == opt_text &&
                             enum_layouts.contains(opt_text) &&
                             available.at(op.inputs[0]) == ref_io &&
                             available.at(op.inputs[1]) == ref_text;
                    }
                    if (!ok) invalid("L001-MIR-007", "invalid io mock operation", op.origin);
                    break;
                }
                case MirOpKind::Fs: {
                    bool read_bytes = op.arithmetic_op == "read_bytes";
                    bool read_text = op.arithmetic_op == "read_text";
                    bool write_bytes = op.arithmetic_op == "write_bytes";
                    bool write_text = op.arithmetic_op == "write_text";
                    bool open_read = op.arithmetic_op == "open_read";
                    bool open_write = op.arithmetic_op == "open_write";
                    bool read_chunk = op.arithmetic_op == "read_chunk";
                    bool write_chunk = op.arithmetic_op == "write_chunk";
                    bool flush = op.arithmetic_op == "flush";
                    bool close = op.arithmetic_op == "close";
                    bool stat_bool = op.arithmetic_op == "exists" || op.arithmetic_op == "is_file" ||
                                     op.arithmetic_op == "is_dir";
                    bool mkdir_all = op.arithmetic_op == "mkdir_all";
                    bool list_dir = op.arithmetic_op == "list_dir";
                    if (!read_bytes && !read_text && !write_bytes && !write_text &&
                        !open_read && !open_write && !read_chunk && !write_chunk &&
                        !flush && !close && !stat_bool && !mkdir_all && !list_dir)
                        invalid("L001-MIR-007", "invalid filesystem operation", op.origin);
                    TypeId result = stat_bool ? scalar_id(ScalarType::Bool) : SemanticModel::intern_type(
                        (read_bytes || read_chunk) ? "Result<Array<U8>,IoError>" :
                        list_dir ? "Result<Array<Text>,IoError>" :
                        read_text ? "Result<Text,IoError>" :
                        (open_read || open_write) ? "Result<File,IoError>" :
                        write_chunk ? "Result<USize,IoError>" : "Result<Unit,IoError>");
                    size_t arity = (read_bytes || read_text || open_read || open_write ||
                                    flush || close || stat_bool || mkdir_all || list_dir) ? 1U : 2U;
                    TypeId path = SemanticModel::intern_type("&Text");
                    TypeId bytes = SemanticModel::intern_type("&Array<U8>");
                    TypeId mut_file = SemanticModel::intern_type("&mut File");
                    bool args_ok = op.inputs.size() == arity;
                    if (args_ok) {
                        if (read_bytes || read_text || open_read || open_write ||
                            stat_bool || mkdir_all || list_dir)
                            args_ok = available.at(op.inputs[0]) == path;
                        else if (write_bytes || write_text)
                            args_ok = available.at(op.inputs[0]) == path &&
                                      available.at(op.inputs[1]) == (write_bytes ? bytes : path);
                        else if (read_chunk)
                            args_ok = available.at(op.inputs[0]) == mut_file &&
                                      available.at(op.inputs[1]) == scalar_id(ScalarType::USize);
                        else if (write_chunk)
                            args_ok = available.at(op.inputs[0]) == mut_file &&
                                      available.at(op.inputs[1]) == bytes;
                        else if (flush)
                            args_ok = available.at(op.inputs[0]) == mut_file;
                        else
                            args_ok = available.at(op.inputs[0]) == file_type();
                    }
                    if (op.type != result || (!stat_bool && !enum_layouts.contains(result)) || !args_ok ||
                        ((read_bytes || read_chunk) && !arrays.contains(SemanticModel::intern_type("Array<U8>"))) ||
                        (list_dir && !arrays.contains(SemanticModel::intern_type("Array<Text>"))))
                        invalid("L001-MIR-007", "filesystem operation type mismatch", op.origin);
                    break;
                }
                case MirOpKind::Tensor: {
                    const auto& name = op.arithmetic_op;
                    bool ctor_f64 = name == "from_f64";
                    bool ctor_f32 = name == "from_f32";
                    bool binary = name == "add" || name == "sub" || name == "mul" ||
                                  name == "matmul" || name == "add_bias" ||
                                  name == "mse_loss" || name == "softmax_ce_loss" ||
                                  name == "concat_cols";
                    bool unary = name == "tanh" || name == "relu" || name == "sum" || name == "mean" ||
                                 name == "transpose" || name == "softmax" || name == "gelu" ||
                                 name == "to_gpu" || name == "to_cpu";
                    bool scale_op = name == "scale";
                    bool shape2_op = name == "reshape" || name == "slice_cols";
                    bool layer_norm_op = name == "layer_norm";
                    bool embedding_op = name == "embedding";
                    bool backward_op = name == "backward";
                    bool zero_grad_op = name == "zero_grad";
                    bool sgd_op = name == "sgd_step";
                    bool adamw_op = name == "adamw_step";
                    bool meta_usize = name == "rows" || name == "cols";
                    bool meta_bool = name == "is_f64" || name == "is_gpu";
                    bool gpu_avail_op = name == "gpu_available";
                    bool extract_f64 = name == "to_f64" || name == "grad_f64";
                    bool extract_f32 = name == "to_f32" || name == "grad_f32";
                    bool item_f64 = name == "item_f64" || name == "grad_norm";
                    bool clip_grad_op = name == "clip_grad_norm";
                    bool item_f32 = name == "item_f32";
                    bool argmax_op = name == "argmax_row";
                    if (!ctor_f64 && !ctor_f32 && !binary && !unary && !scale_op && !shape2_op &&
                        !layer_norm_op && !embedding_op && !backward_op && !zero_grad_op &&
                        !sgd_op && !adamw_op && !meta_usize && !meta_bool && !gpu_avail_op &&
                        !extract_f64 && !extract_f32 && !item_f64 && !clip_grad_op && !item_f32 && !argmax_op)
                        invalid("L001-MIR-007", "invalid tensor operation", op.origin);
                    TypeId ref_t = SemanticModel::intern_type("&Tensor");
                    TypeId mut_t = SemanticModel::intern_type("&mut Tensor");
                    TypeId ref_f64 = SemanticModel::intern_type("&Array<F64>");
                    TypeId ref_f32 = SemanticModel::intern_type("&Array<F32>");
                    TypeId ref_usize = SemanticModel::intern_type("&Array<USize>");
                    size_t arity = adamw_op ? 9U :
                                   (ctor_f64 || ctor_f32 || layer_norm_op) ? 4U :
                                   shape2_op ? 3U :
                                   (binary || scale_op || embedding_op || sgd_op || clip_grad_op || argmax_op) ? 2U :
                                   gpu_avail_op ? 0U : 1U;
                    bool args_ok = op.inputs.size() == arity;
                    if (args_ok) {
                        if (ctor_f64 || ctor_f32)
                            args_ok = available.at(op.inputs[0]) == scalar_id(ScalarType::USize) &&
                                      available.at(op.inputs[1]) == scalar_id(ScalarType::USize) &&
                                      available.at(op.inputs[2]) == (ctor_f64 ? ref_f64 : ref_f32) &&
                                      available.at(op.inputs[3]) == bool_type();
                        else if (binary)
                            args_ok = available.at(op.inputs[0]) == ref_t &&
                                      available.at(op.inputs[1]) == ref_t;
                        else if (scale_op)
                            args_ok = available.at(op.inputs[0]) == ref_t &&
                                      available.at(op.inputs[1]) == scalar_id(ScalarType::F64);
                        else if (shape2_op)
                            args_ok = available.at(op.inputs[0]) == ref_t &&
                                      available.at(op.inputs[1]) == scalar_id(ScalarType::USize) &&
                                      available.at(op.inputs[2]) == scalar_id(ScalarType::USize);
                        else if (layer_norm_op)
                            args_ok = available.at(op.inputs[0]) == ref_t &&
                                      available.at(op.inputs[1]) == ref_t &&
                                      available.at(op.inputs[2]) == ref_t &&
                                      available.at(op.inputs[3]) == scalar_id(ScalarType::F64);
                        else if (embedding_op)
                            args_ok = available.at(op.inputs[0]) == ref_t &&
                                      available.at(op.inputs[1]) == ref_usize;
                        else if (backward_op || zero_grad_op)
                            args_ok = available.at(op.inputs[0]) == mut_t;
                        else if (sgd_op || clip_grad_op)
                            args_ok = available.at(op.inputs[0]) == mut_t &&
                                      available.at(op.inputs[1]) == scalar_id(ScalarType::F64);
                        else if (adamw_op)
                            args_ok = available.at(op.inputs[0]) == mut_t &&
                                      available.at(op.inputs[1]) == mut_t &&
                                      available.at(op.inputs[2]) == mut_t &&
                                      available.at(op.inputs[3]) == scalar_id(ScalarType::F64) &&
                                      available.at(op.inputs[4]) == scalar_id(ScalarType::F64) &&
                                      available.at(op.inputs[5]) == scalar_id(ScalarType::F64) &&
                                      available.at(op.inputs[6]) == scalar_id(ScalarType::F64) &&
                                      available.at(op.inputs[7]) == scalar_id(ScalarType::F64) &&
                                      available.at(op.inputs[8]) == scalar_id(ScalarType::USize);
                        else if (argmax_op)
                            args_ok = available.at(op.inputs[0]) == ref_t &&
                                      available.at(op.inputs[1]) == scalar_id(ScalarType::USize);
                        else if (!gpu_avail_op)
                            args_ok = available.at(op.inputs[0]) == ref_t;
                    }
                    TypeId expected =
                        (ctor_f64 || ctor_f32 || binary || unary || scale_op || shape2_op || layer_norm_op || embedding_op) ?
                            SemanticModel::intern_type("Result<Tensor,TensorError>") :
                        extract_f64 ? SemanticModel::intern_type("Result<Array<F64>,TensorError>") :
                        extract_f32 ? SemanticModel::intern_type("Result<Array<F32>,TensorError>") :
                        (item_f64 || clip_grad_op) ? SemanticModel::intern_type("Result<F64,TensorError>") :
                        item_f32 ? SemanticModel::intern_type("Result<F32,TensorError>") :
                        argmax_op ? SemanticModel::intern_type("Result<USize,TensorError>") :
                        (backward_op || sgd_op || adamw_op) ? SemanticModel::intern_type("Result<Unit,TensorError>") :
                        zero_grad_op ? scalar_id(ScalarType::Unit) :
                        meta_usize ? scalar_id(ScalarType::USize) : bool_type();
                    bool needs_enum = !zero_grad_op && !meta_usize && !meta_bool && !gpu_avail_op;
                    if (op.type != expected || !args_ok || (needs_enum && !enum_layouts.contains(expected)))
                        invalid("L001-MIR-007", "tensor operation type mismatch", op.origin);
                    break;
                }
                case MirOpKind::Json: {
                    const auto& jop = op.arithmetic_op;
                    TypeId ref_j = SemanticModel::intern_type("&Json");
                    TypeId ref_t = SemanticModel::intern_type("&Text");
                    TypeId arr_j = SemanticModel::intern_type("Array<Json>");
                    TypeId arr_t = SemanticModel::intern_type("Array<Text>");
                    TypeId map_tj = SemanticModel::intern_type("Map<Text,Json>");
                    size_t arity = jop == "null" ? 0U :
                                   (jop == "get_index" || jop == "get_key") ? 2U : 1U;
                    bool known = jop == "parse" || jop == "stringify" || jop == "null" ||
                                 jop == "from_bool" || jop == "from_i64" || jop == "from_f64" ||
                                 jop == "from_text" || jop == "from_array" || jop == "from_object" ||
                                 jop == "clone" || jop == "kind" || jop == "as_bool" ||
                                 jop == "as_i64" || jop == "as_f64" || jop == "as_text" ||
                                 jop == "len" || jop == "get_index" || jop == "get_key" ||
                                 jop == "keys" || jop == "to_array" || jop == "to_object";
                    bool args_ok = known && op.inputs.size() == arity;
                    if (args_ok) {
                        if (jop == "parse" || jop == "from_text")
                            args_ok = available.at(op.inputs[0]) == ref_t;
                        else if (jop == "from_bool")
                            args_ok = available.at(op.inputs[0]) == bool_type();
                        else if (jop == "from_i64")
                            args_ok = available.at(op.inputs[0]) == i64_type();
                        else if (jop == "from_f64")
                            args_ok = available.at(op.inputs[0]) == scalar_id(ScalarType::F64);
                        else if (jop == "from_array")
                            args_ok = available.at(op.inputs[0]) == arr_j && arrays.contains(arr_j);
                        else if (jop == "from_object")
                            args_ok = available.at(op.inputs[0]) == map_tj && maps.contains(map_tj);
                        else if (jop == "get_index")
                            args_ok = available.at(op.inputs[0]) == ref_j &&
                                      available.at(op.inputs[1]) == scalar_id(ScalarType::USize);
                        else if (jop == "get_key")
                            args_ok = available.at(op.inputs[0]) == ref_j &&
                                      available.at(op.inputs[1]) == ref_t;
                        else if (jop != "null")
                            args_ok = available.at(op.inputs[0]) == ref_j;
                    }
                    TypeId expected =
                        (jop == "parse" || jop == "from_f64") ? SemanticModel::intern_type("Result<Json,JsonError>") :
                        jop == "stringify" ? text_type() :
                        (jop == "null" || jop == "from_bool" || jop == "from_i64" || jop == "from_text" ||
                         jop == "from_array" || jop == "from_object" || jop == "clone") ? json_type() :
                        jop == "kind" ? SemanticModel::intern_type("JsonKind") :
                        jop == "as_bool" ? SemanticModel::intern_type("Option<Bool>") :
                        jop == "as_i64" ? SemanticModel::intern_type("Option<I64>") :
                        jop == "as_f64" ? SemanticModel::intern_type("Option<F64>") :
                        jop == "as_text" ? SemanticModel::intern_type("Option<Text>") :
                        jop == "len" ? scalar_id(ScalarType::USize) :
                        (jop == "get_index" || jop == "get_key") ? SemanticModel::intern_type("Option<Json>") :
                        jop == "keys" ? arr_t :
                        jop == "to_array" ? SemanticModel::intern_type("Option<Array<Json>>") :
                        SemanticModel::intern_type("Option<Map<Text,Json>>");
                    bool needs_enum = jop == "parse" || jop == "from_f64" || jop == "kind" ||
                                      jop == "as_bool" || jop == "as_i64" || jop == "as_f64" ||
                                      jop == "as_text" || jop == "get_index" || jop == "get_key" ||
                                      jop == "to_array" || jop == "to_object";
                    if (!args_ok || op.type != expected ||
                        (needs_enum && !enum_layouts.contains(expected)) ||
                        (jop == "keys" && !arrays.contains(arr_t)) ||
                        (jop == "to_array" && !arrays.contains(arr_j)) ||
                        (jop == "to_object" && !maps.contains(map_tj)))
                        invalid("L001-MIR-007", "json operation type mismatch", op.origin);
                    break;
                }
                case MirOpKind::ArrayConstruct: {
                    auto array = arrays.find(op.type);
                    if (array == arrays.end())
                        invalid("L001-MIR-007", "array construction type mismatch", op.origin);
                    for (ValueId input : op.inputs)
                        if (available.at(input) != array->second->element)
                            invalid("L001-MIR-007", "array element type mismatch", op.origin);
                    break;
                }
                case MirOpKind::ArrayGet: {
                    if (op.inputs.size() != 2 ||
                        available.at(op.inputs[1]) != scalar_id(ScalarType::USize))
                        invalid("L001-MIR-007", "invalid array index", op.origin);
                    auto borrow = borrows.find(available.at(op.inputs[0]));
                    if (borrow == borrows.end() || !arrays.contains(borrow->second.base) ||
                        arrays.at(borrow->second.base)->element != op.type || owned_type(op.type))
                        invalid("L001-MIR-007", "array index type mismatch", op.origin);
                    break;
                }
                case MirOpKind::ArraySet: {
                    if (op.inputs.size() != 3 || op.type != scalar_id(ScalarType::Unit) ||
                        available.at(op.inputs[1]) != scalar_id(ScalarType::USize))
                        invalid("L001-MIR-007", "invalid array assignment", op.origin);
                    auto borrow = borrows.find(available.at(op.inputs[0]));
                    if (borrow == borrows.end() || !borrow->second.mutable_borrow ||
                        !arrays.contains(borrow->second.base) ||
                        arrays.at(borrow->second.base)->element != available.at(op.inputs[2]))
                        invalid("L001-MIR-007", "array assignment type mismatch", op.origin);
                    break;
                }
                case MirOpKind::ArrayCall: {
                    bool read = op.arithmetic_op == "len" || op.arithmetic_op == "capacity" ||
                                op.arithmetic_op == "clone";
                    bool write = op.arithmetic_op == "push" || op.arithmetic_op == "reserve" ||
                                 op.arithmetic_op == "pop" || op.arithmetic_op == "sort" ||
                                 op.arithmetic_op == "extend";
                    size_t arity = (op.arithmetic_op == "push" || op.arithmetic_op == "reserve" ||
                                    op.arithmetic_op == "extend") ? 2U : 1U;
                    if ((!read && !write) || op.inputs.size() != arity)
                        invalid("L001-MIR-007", "invalid array operation", op.origin);
                    auto borrow = borrows.find(available.at(op.inputs[0]));
                    if (borrow == borrows.end() || !arrays.contains(borrow->second.base) ||
                        borrow->second.mutable_borrow != write)
                        invalid("L001-MIR-007", "array operation borrow mismatch", op.origin);
                    TypeId array = borrow->second.base;
                    TypeId result = op.arithmetic_op == "pop" ?
                        SemanticModel::intern_type("Option<" +
                            arrays.at(array)->name.substr(6)) :
                        op.arithmetic_op == "clone" ? array :
                        read ? scalar_id(ScalarType::USize) : scalar_id(ScalarType::Unit);
                    bool extend_ok = true;
                    if (op.arithmetic_op == "extend") {
                        auto src_borrow = borrows.find(available.at(op.inputs[1]));
                        extend_ok = src_borrow != borrows.end() &&
                                    !src_borrow->second.mutable_borrow &&
                                    src_borrow->second.base == array;
                    }
                    if (op.type != result || !extend_ok ||
                        (op.arithmetic_op == "pop" && !enum_layouts.contains(result)) ||
                        (op.arithmetic_op == "sort" &&
                         arrays.at(array)->element != scalar_id(ScalarType::I64) &&
                         arrays.at(array)->element != scalar_id(ScalarType::U64)) ||
                        (op.arithmetic_op == "push" && available.at(op.inputs[1]) != arrays.at(array)->element) ||
                        (op.arithmetic_op == "reserve" &&
                         available.at(op.inputs[1]) != scalar_id(ScalarType::USize)))
                        invalid("L001-MIR-007", "array operation type mismatch", op.origin);
                    break;
                }
                case MirOpKind::MapCall: {
                    if (op.arithmetic_op == "new") {
                        if (!op.inputs.empty() || !maps.contains(op.type))
                            invalid("L001-MIR-007", "invalid map_new operation", op.origin);
                        break;
                    }
                    bool read = op.arithmetic_op == "len" || op.arithmetic_op == "contains" ||
                                op.arithmetic_op == "get" || op.arithmetic_op == "keys" ||
                                op.arithmetic_op == "clone";
                    bool write = op.arithmetic_op == "insert" || op.arithmetic_op == "remove" ||
                                 op.arithmetic_op == "clear";
                    size_t arity = op.arithmetic_op == "insert" ? 3U :
                                   (op.arithmetic_op == "contains" || op.arithmetic_op == "get" ||
                                    op.arithmetic_op == "remove") ? 2U : 1U;
                    if ((!read && !write) || op.inputs.size() != arity)
                        invalid("L001-MIR-007", "invalid map operation", op.origin);
                    auto borrow = borrows.find(available.at(op.inputs[0]));
                    if (borrow == borrows.end() || !maps.contains(borrow->second.base) ||
                        borrow->second.mutable_borrow != write)
                        invalid("L001-MIR-007", "map operation borrow mismatch", op.origin);
                    const auto& map_layout = *maps.at(borrow->second.base);
                    TypeId lookup_key = map_layout.key == text_type() ?
                        SemanticModel::intern_type("&Text") : map_layout.key;
                    if ((op.arithmetic_op == "contains" || op.arithmetic_op == "get" ||
                         op.arithmetic_op == "remove") && available.at(op.inputs[1]) != lookup_key)
                        invalid("L001-MIR-007", "map lookup key type mismatch", op.origin);
                    if (op.arithmetic_op == "insert" &&
                        (available.at(op.inputs[1]) != map_layout.key ||
                         available.at(op.inputs[2]) != map_layout.value))
                        invalid("L001-MIR-007", "map insert key/value type mismatch", op.origin);
                    // Extract key and value names from "Map<K,V>" carefully (balancing '<' and '>').
                    std::string inner = map_layout.name.substr(4, map_layout.name.size() - 5);
                    size_t comma = 0;
                    int angle = 0;
                    for (size_t idx = 0; idx < inner.size(); ++idx) {
                        if (inner[idx] == '<') ++angle;
                        else if (inner[idx] == '>') --angle;
                        else if (inner[idx] == ',' && angle == 0) { comma = idx; break; }
                    }
                    std::string key_str = inner.substr(0, comma);
                    std::string val_str = inner.substr(comma + 1);
                    TypeId expected_res =
                        op.arithmetic_op == "len" ? scalar_id(ScalarType::USize) :
                        op.arithmetic_op == "contains" ? bool_type() :
                        op.arithmetic_op == "clear" ? scalar_id(ScalarType::Unit) :
                        op.arithmetic_op == "keys" ? SemanticModel::intern_type("Array<" + key_str + ">") :
                        op.arithmetic_op == "clone" ? map_layout.type :
                        SemanticModel::intern_type("Option<" + val_str + ">");
                    if (op.type != expected_res ||
                        (op.arithmetic_op == "keys" && !arrays.contains(expected_res)) ||
                        ((op.arithmetic_op == "get" || op.arithmetic_op == "insert" ||
                          op.arithmetic_op == "remove") && !enum_layouts.contains(expected_res)))
                        invalid("L001-MIR-007", "map operation result type mismatch", op.origin);
                    break;
                }
                case MirOpKind::Call: {
                    auto callee = signatures.find(op.callee);
                    if (callee == signatures.end() || op.inputs.size() != callee->second->parameters.size() ||
                        op.type != callee->second->result_type)
                        invalid("L001-MIR-007", "call signature mismatch", op.origin);
                    for (size_t i = 0; i < op.inputs.size(); ++i)
                        if (available.at(op.inputs[i]) != callee->second->parameters[i].type)
                            invalid("L001-MIR-007", "call argument type mismatch", op.origin);
                    break;
                }
                case MirOpKind::RecordConstruct: {
                    auto layout = layouts.find(op.type);
                    if (layout == layouts.end() || op.inputs.size() != layout->second->fields.size() ||
                        op.field_names.size() != op.inputs.size())
                        invalid("L001-MIR-007", "record constructor field count mismatch", op.origin);
                    std::set<std::string> supplied;
                    for (size_t i = 0; i < op.inputs.size(); ++i) {
                        auto field = std::find_if(layout->second->fields.begin(), layout->second->fields.end(),
                            [&](const HirRecordField& candidate) { return candidate.name == op.field_names[i]; });
                        if (field == layout->second->fields.end() || !supplied.insert(op.field_names[i]).second ||
                            available.at(op.inputs[i]) != field->type)
                            invalid("L001-MIR-007", "record constructor field mismatch", op.origin);
                    }
                    break;
                }
                case MirOpKind::RecordField: {
                    if (op.inputs.size() != 1)
                        invalid("L001-MIR-007", "record field access arity mismatch", op.origin);
                    auto layout = layouts.find(available.at(op.inputs[0]));
                    if (layout == layouts.end())
                        invalid("L001-MIR-007", "field access base is not a record", op.origin);
                    auto field = std::find_if(layout->second->fields.begin(), layout->second->fields.end(),
                        [&](const HirRecordField& candidate) { return candidate.name == op.field_name; });
                    if (field == layout->second->fields.end() || field->type != op.type)
                        invalid("L001-MIR-007", "record field access type mismatch", op.origin);
                    break;
                }
                case MirOpKind::EnumConstruct: {
                    auto layout = enum_layouts.find(op.type);
                    if (layout == enum_layouts.end())
                        invalid("L001-MIR-007", "enum constructor type mismatch", op.origin);
                    auto variant = std::find_if(layout->second->variants.begin(), layout->second->variants.end(),
                        [&](const HirEnumVariant& item) { return item.name == op.field_name; });
                    if (variant == layout->second->variants.end() || op.inputs.size() != variant->payload.size())
                        invalid("L001-MIR-007", "enum constructor payload arity mismatch for '" +
                                layout->second->name + "." + op.field_name + "'", op.origin);
                    for (size_t i = 0; i < op.inputs.size(); ++i)
                        if (available.at(op.inputs[i]) != variant->payload[i])
                            invalid("L001-MIR-007", "enum constructor payload type mismatch", op.origin);
                    break;
                }
                case MirOpKind::EnumTag:
                    if (op.inputs.size() != 1 || op.type != scalar_id(ScalarType::U32) ||
                        !enum_layouts.contains(available.at(op.inputs[0])))
                        invalid("L001-MIR-007", "enum tag operation type mismatch", op.origin);
                    break;
                case MirOpKind::EnumPayload: {
                    if (op.inputs.size() != 1)
                        invalid("L001-MIR-007", "enum payload arity mismatch", op.origin);
                    auto layout = enum_layouts.find(available.at(op.inputs[0]));
                    if (layout == enum_layouts.end())
                        invalid("L001-MIR-007", "enum payload base type mismatch", op.origin);
                    auto variant = std::find_if(layout->second->variants.begin(), layout->second->variants.end(),
                        [&](const HirEnumVariant& item) { return item.name == op.field_name; });
                    if (variant == layout->second->variants.end() ||
                        op.parameter_index >= variant->payload.size() ||
                        op.type != variant->payload[op.parameter_index])
                        invalid("L001-MIR-007", "enum payload type mismatch", op.origin);
                    break;
                }
                case MirOpKind::Check: break;
                default: invalid("L001-MIR-007", "unknown MIR operation", op.origin);
                }
                available.emplace(op.result, op.type);
            }
            if (pending_check)
                invalid("L001-MIR-007", "arithmetic check has no operation", pending_check->origin);
            const auto& term = block.terminator;
            if (term.kind == MirTerminatorKind::None)
                invalid("L001-MIR-003", "block has no terminator", term.origin);
            verify_origin(program, term.origin);
            auto edge = [&](BlockId target, const std::vector<ValueId>& arguments) {
                auto found = blocks.find(target);
                if (found == blocks.end()) invalid("L001-MIR-004", "successor block does not exist", term.origin);
                if (arguments.size() != found->second->parameters.size())
                    invalid("L001-MIR-004", "successor argument count mismatch", term.origin);
                for (size_t i = 0; i < arguments.size(); ++i) {
                    auto value = available.find(arguments[i]);
                    if (value == available.end()) invalid("L001-MIR-006", "edge loads unavailable value", term.origin);
                    if (value->second != found->second->parameters[i].type)
                        invalid("L001-MIR-004", "successor argument type mismatch", term.origin);
                }
            };
            if (term.kind == MirTerminatorKind::Return) {
                if (term.true_target.value || term.false_target.value ||
                    !term.true_arguments.empty() || !term.false_arguments.empty())
                    invalid("L001-MIR-003", "return has successor data", term.origin);
                auto value = available.find(term.value);
                if (value == available.end()) invalid("L001-MIR-006", "return loads unavailable value", term.origin);
                if (value->second != function.result_type)
                    invalid("L001-MIR-004", "return type mismatch", term.origin);
            } else if (term.kind == MirTerminatorKind::Jump) {
                if (term.value.value || term.false_target.value || !term.false_arguments.empty())
                    invalid("L001-MIR-003", "jump has unrelated terminator data", term.origin);
                edge(term.true_target, term.true_arguments);
            } else if (term.kind == MirTerminatorKind::Branch) {
                auto condition = available.find(term.value);
                if (condition == available.end())
                    invalid("L001-MIR-006", "branch loads unavailable condition", term.origin);
                if (condition->second != bool_type())
                    invalid("L001-MIR-004", "branch condition must be Bool", term.origin);
                edge(term.true_target, term.true_arguments);
                edge(term.false_target, term.false_arguments);
            } else if (term.kind == MirTerminatorKind::Trap) {
                if (term.value.value || term.true_target.value || term.false_target.value ||
                    !term.true_arguments.empty() || !term.false_arguments.empty())
                    invalid("L001-MIR-003", "trap has successor or value data", term.origin);
            } else {
                invalid("L001-MIR-003", "unknown MIR terminator", term.origin);
            }
        }
        using OwnerState = std::map<SymbolId, uint8_t>;
        constexpr uint8_t never = 1, live = 2, moved = 4, dropped = 8;
        OwnerState initial;
        for (const auto& [symbol, owner] : owners)
            initial.emplace(symbol, owner.parameter ? live : never);
        std::map<BlockId, OwnerState> incoming;
        incoming.emplace(function.entry, initial);
        std::vector<BlockId> pending{function.entry};
        std::set<BlockId> queued{function.entry};
        while (!pending.empty()) {
            BlockId id = pending.back();
            pending.pop_back();
            queued.erase(id);
            OwnerState state = incoming.at(id);
            const MirBlock& block = *blocks.at(id);
            for (const auto& op : block.operations) {
                if (op.kind == MirOpKind::Own) {
                    auto& status = state.at(op.owner);
                    if (status & live)
                        invalid("L001-MIR-009", "owned slot initialized while live", op.origin);
                    status = live;
                } else if (op.kind == MirOpKind::Move && op.owner.value) {
                    auto& status = state.at(op.owner);
                    if (status != live)
                        invalid("L001-MIR-009", "move of unavailable owner", op.origin);
                    status = moved;
                } else if (op.kind == MirOpKind::Drop) {
                    auto& status = state.at(op.owner);
                    if ((status & dropped) || status == never)
                        invalid("L001-MIR-009", "double drop or drop of uninitialized owner", op.origin);
                    status = dropped;
                }
            }
            const auto& term = block.terminator;
            if (term.kind == MirTerminatorKind::Return) {
                for (const auto& [symbol, status] : state) {
                    (void)symbol;
                    if (status & live)
                        invalid("L001-MIR-009", "return leaves owned value live", term.origin);
                }
            }
            auto propagate = [&](BlockId target) {
                if (!target.value) return;
                auto [found, inserted] = incoming.emplace(target, state);
                bool changed = inserted;
                if (!inserted)
                    for (auto& [symbol, status] : found->second) {
                        uint8_t merged = status | state.at(symbol);
                        changed = changed || merged != status;
                        status = merged;
                    }
                if (changed && queued.insert(target).second) pending.push_back(target);
            };
            if (term.kind == MirTerminatorKind::Jump || term.kind == MirTerminatorKind::Branch)
                propagate(term.true_target);
            if (term.kind == MirTerminatorKind::Branch) propagate(term.false_target);
        }
    }
    if (program.target_layout_model != "c17-pointer64-align8-v1" ||
        program.type_layouts != compute_mir_layouts(program))
        invalid("L001-MIR-010", "target-specific MIR layout metadata is missing or stale", {});
}


} // namespace l001
