// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "mir.hpp"
#include "scalar.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <functional>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace l001 {
namespace {

TypeId i32_type() { return scalar_id(ScalarType::I32); }
TypeId i64_type() { return scalar_id(ScalarType::I64); }
TypeId bool_type() { return scalar_id(ScalarType::Bool); }
TypeId text_type() { return SemanticModel::intern_type("Text"); }
TypeId numeric_error_type() { return SemanticModel::intern_type("NumericError"); }
bool integer_mir_type(TypeId type) {
    auto scalar = scalar_from_id(type);
    return scalar && integer_type(*scalar);
}
std::optional<TypeId> numeric_result_target(const MirProgram& program, TypeId type) {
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
bool floating_mir_type(TypeId type) {
    auto scalar = scalar_from_id(type);
    return scalar && floating_type(*scalar);
}

uint64_t magnitude(std::string_view spelling, Span at) {
    bool hex = spelling.starts_with("0x");
    std::string plain;
    for (size_t i = hex ? 2 : 0; i < spelling.size(); ++i)
        if (spelling[i] != '_') plain.push_back(spelling[i]);
    uint64_t result = 0;
    auto parsed = std::from_chars(plain.data(), plain.data() + plain.size(), result, hex ? 16 : 10);
    if (parsed.ec != std::errc{} || parsed.ptr != plain.data() + plain.size())
        throw Diagnostic(at, "integer literal is too large");
    return result;
}

uint64_t max_positive(TypeId type) {
    auto scalar = scalar_from_id(type);
    if (!scalar || !integer_type(*scalar)) throw std::logic_error("MIR expected integer type");
    return integer_literal_max(*scalar);
}

std::string_view binary_helper(std::string_view op) {
    if (op == "+") return "add";
    if (op == "-") return "sub";
    if (op == "*") return "mul";
    if (op == "/") return "div";
    if (op == "%") return "mod";
    return {};
}
bool checked_binary(std::string_view op) { return !binary_helper(op).empty() || op == "<<" || op == ">>"; }
bool bitwise_binary(std::string_view op) { return op == "&" || op == "|" || op == "^"; }
bool comparison_op(std::string_view op) {
    return op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=";
}

class Lowerer {
public:
    Lowerer(const SemanticModel& semantic, const SourceSnapshot& source)
        : semantic_(semantic), source_(source) {}

    MirProgram lower() {
        MirProgram program{semantic_.file_id(), semantic_.document_hash(), source_.bytes().size(),
                           {}, {}, {}, {}, {}};
        std::function<std::string(const HirNode&)> canonical = [&](const HirNode& node) {
            std::string name = node.name;
            if (!node.children.empty()) {
                name += "<";
                for (size_t i = 0; i < node.children.size(); ++i) {
                    if (i) name += ",";
                    name += canonical(semantic_.node(node.children[i]));
                }
                name += ">";
            }
            return name;
        };
        for (const auto& node : semantic_.nodes()) {
            if (node.kind != HirKind::Type || !node.type ||
                (node.ownership != OwnershipMode::SharedBorrow &&
                 node.ownership != OwnershipMode::MutableBorrow)) continue;
            MirBorrowType borrowed{*node.type, SemanticModel::intern_type(canonical(node)),
                                   node.ownership == OwnershipMode::MutableBorrow};
            if (auto scalar = scalar_from_name(canonical(node))) borrowed.base = scalar_id(*scalar);
            borrow_types_.emplace(borrowed.type, borrowed);
        }
        auto register_place = [&](TypeId base, std::string_view name) {
            for (bool mut : {false, true}) {
                TypeId id = SemanticModel::intern_type((mut ? "&mut " : "&") + std::string(name));
                borrow_types_.emplace(id, MirBorrowType{id, base, mut});
            }
        };
        for (ScalarType scalar : {ScalarType::Unit, ScalarType::Bool, ScalarType::I8,
             ScalarType::I16, ScalarType::I32, ScalarType::I64, ScalarType::U8,
             ScalarType::U16, ScalarType::U32, ScalarType::U64, ScalarType::USize,
             ScalarType::F32, ScalarType::F64})
            register_place(scalar_id(scalar), scalar_name(scalar));
        register_place(text_type(), "Text");
        for (const auto& [name, layout] : semantic_.arrays()) register_place(layout.type, name);
        for (const auto& [name, layout] : semantic_.records()) register_place(layout.type, name);
        for (const auto& [name, layout] : semantic_.enums()) register_place(layout.type, name);
        for (const auto& [id, borrowed] : borrow_types_) { (void)id; program.borrow_types.push_back(borrowed); }
        for (const auto& declaration : semantic_.declarations()) {
            const auto& node = semantic_.node(declaration.node);
            if (node.kind != HirKind::Function && node.kind != HirKind::ExternFunction) continue;
            auto& types = signatures_[declaration.symbol];
            for (NodeId child : node.children) {
                const auto& item = semantic_.node(child);
                if (item.kind == HirKind::Parameter) types.push_back(*item.type);
            }
        }
        for (const auto& declaration : semantic_.declarations()) {
            const auto& node = semantic_.node(declaration.node);
            if (node.kind == HirKind::Function) program.functions.push_back(function(declaration, node));
            else if (node.kind == HirKind::ExternFunction) {
                if (!node.type) throw std::logic_error("extern HIR function lacks result type");
                MirFunction fn;
                fn.symbol = declaration.symbol;
                fn.name = node.name;
                fn.result_type = *node.type;
                fn.origin = node.origin;
                fn.external = true;
                for (NodeId child_id : node.children) {
                    const auto& child = semantic_.node(child_id);
                    if (child.kind == HirKind::Parameter) {
                        if (!child.type || !child.resolved_symbol)
                            throw std::logic_error("extern HIR parameter lacks type or symbol");
                        fn.parameters.push_back({*child.resolved_symbol, child.name, *child.type, child.origin});
                    }
                }
                program.functions.push_back(std::move(fn));
            }
        }
        for (const auto& [name, layout] : semantic_.records()) {
            (void)name;
            program.records.push_back(layout);
        }
        for (const auto& [name, layout] : semantic_.enums()) {
            (void)name;
            program.enums.push_back(layout);
        }
        for (const auto& [name, layout] : semantic_.arrays()) {
            (void)name;
            program.arrays.push_back(layout);
        }
        return program;
    }

private:
    const SemanticModel& semantic_;
    const SourceSnapshot& source_;
    MirFunction* active_ = nullptr;
    BlockId current_{1};
    uint32_t next_block_ = 1;
    uint32_t next_value_ = 1;
    std::map<SymbolId, size_t> parameters_;
    std::map<SymbolId, ValueId> locals_;
    std::map<ValueId, TypeId> value_types_;
    std::map<TypeId, MirBorrowType> borrow_types_;
    std::map<SymbolId, std::vector<TypeId>> signatures_;
    std::map<ValueId, std::pair<SymbolId, ValueId>> borrowed_roots_;
    std::map<ValueId, ValueId> borrowed_temporaries_;
    struct InFlight {
        SymbolId value;
        std::optional<SymbolId> cleanup;
        std::optional<SymbolId> borrowed_root;
        std::optional<SymbolId> root_pointer;
        bool borrowed_temporary = false;
        bool mutable_borrow = false;
    };
    std::vector<InFlight> in_flight_;
    uint64_t next_flight_ = 1;
    std::vector<std::vector<SymbolId>> ownership_scopes_;
    std::vector<std::vector<SymbolId>> lexical_scopes_;
    struct LoopContext {
        BlockId continue_target;
        BlockId break_target;
        std::map<SymbolId, ValueId> continue_shape;
        std::map<SymbolId, ValueId> break_shape;
        size_t scope_depth = 0;
    };
    std::vector<LoopContext> loops_;

    MirBlock& block() { return active_->blocks.at(current_.value - 1); }
    MirBlock& block(BlockId id) { return active_->blocks.at(id.value - 1); }
    BlockId new_block() {
        BlockId id{++next_block_};
        active_->blocks.push_back({id, {}, {}, {}});
        return id;
    }
    ValueId parameter(BlockId id, TypeId type, SourceOrigin origin) {
        ValueId value{next_value_++};
        block(id).parameters.push_back({value, type, std::move(origin)});
        value_types_.emplace(value, type);
        return value;
    }
    struct LocalBlock { BlockId id; std::map<SymbolId, ValueId> locals; };
    LocalBlock with_locals(const std::map<SymbolId, ValueId>& incoming, SourceOrigin origin) {
        LocalBlock result{new_block(), {}};
        for (const auto& [symbol, value] : incoming)
            result.locals.emplace(symbol, parameter(result.id, value_types_.at(value), origin));
        return result;
    }
    static std::vector<ValueId> arguments(const std::map<SymbolId, ValueId>& values,
                                           const std::map<SymbolId, ValueId>& shape) {
        std::vector<ValueId> result;
        for (const auto& [symbol, ignored] : shape) {
            (void)ignored;
            result.push_back(values.at(symbol));
        }
        return result;
    }
    void jump(BlockId target, const std::map<SymbolId, ValueId>& shape,
              SourceOrigin origin, std::optional<ValueId> result = std::nullopt) {
        MirTerminator term;
        term.kind = MirTerminatorKind::Jump;
        term.origin = std::move(origin);
        term.true_target = target;
        term.true_arguments = arguments(locals_, shape);
        if (result) term.true_arguments.push_back(*result);
        block().terminator = std::move(term);
    }
    ValueId select_value(ValueId condition, TypeId type, SourceOrigin origin,
                         const std::function<ValueId()>& yes,
                         const std::function<ValueId()>& no) {
        auto incoming = locals_;
        auto yes_block = with_locals(incoming, origin);
        auto no_block = with_locals(incoming, origin);
        MirTerminator branch;
        branch.kind = MirTerminatorKind::Branch;
        branch.origin = origin;
        branch.value = condition;
        branch.true_target = yes_block.id;
        branch.false_target = no_block.id;
        branch.true_arguments = arguments(incoming, incoming);
        branch.false_arguments = branch.true_arguments;
        block().terminator = std::move(branch);

        current_ = yes_block.id;
        locals_ = yes_block.locals;
        ValueId yes_value = yes();
        BlockId yes_end = current_;
        auto yes_locals = locals_;
        current_ = no_block.id;
        locals_ = no_block.locals;
        ValueId no_value = no();
        BlockId no_end = current_;
        auto no_locals = locals_;

        auto join = with_locals(incoming, origin);
        ValueId result = parameter(join.id, type, origin);
        current_ = yes_end;
        locals_ = yes_locals;
        jump(join.id, incoming, origin, yes_value);
        current_ = no_end;
        locals_ = no_locals;
        jump(join.id, incoming, origin, no_value);
        current_ = join.id;
        locals_ = std::move(join.locals);
        return result;
    }

    const HirNode& only_child(const HirNode& node) const {
        if (node.children.size() != 1) throw std::logic_error("M0 HIR expected one child");
        return semantic_.node(node.children[0]);
    }
    TypeId checked_type(const HirNode& node) const {
        if (node.kind == HirKind::Group) return checked_type(only_child(node));
        if (!node.type || (!scalar_from_id(*node.type) && *node.type != text_type() &&
                           !semantic_.record_layout(*node.type) &&
                           !semantic_.enum_layout(*node.type) &&
                           !semantic_.array_layout(*node.type) && !borrow_types_.contains(*node.type)))
            throw std::logic_error("M0 HIR expression lacks checked scalar type");
        return *node.type;
    }
    ValueId add(MirOperation operation) {
        if (operation.kind != MirOpKind::Check) operation.result = {next_value_++};
        ValueId value = operation.result;
        if (value.value) value_types_.emplace(value, operation.type);
        block().operations.push_back(std::move(operation));
        return value;
    }
    bool owned_type(TypeId type) const {
        if (type == text_type()) return true;
        if (semantic_.array_layout(type)) return true;
        if (auto record = semantic_.record_layout(type)) return !record->copy;
        if (auto enumeration = semantic_.enum_layout(type)) return !enumeration->copy;
        return false;
    }
    void own(SymbolId symbol, ValueId value, SourceOrigin origin) {
        MirOperation op;
        op.kind = MirOpKind::Own;
        op.type = scalar_id(ScalarType::Unit);
        op.origin = std::move(origin);
        op.owner = symbol;
        op.inputs = {value};
        add(std::move(op));
    }
    void drop_value(ValueId value, SourceOrigin origin, SymbolId owner = {}) {
        MirOperation op;
        op.kind = owner.value ? MirOpKind::Drop : MirOpKind::DropValue;
        op.type = scalar_id(ScalarType::Unit);
        op.origin = std::move(origin);
        op.owner = owner;
        op.inputs = {value};
        add(std::move(op));
    }
    ValueId consuming_subject(const HirNode& node) {
        if (node.kind == HirKind::Group) return consuming_subject(only_child(node));
        if (node.kind == HirKind::Name && node.resolved_symbol &&
            owned_type(checked_type(node)) && node.ownership == OwnershipMode::Moved) {
            MirOperation move;
            move.kind = MirOpKind::Move;
            move.type = checked_type(node);
            move.origin = node.origin;
            move.owner = *node.resolved_symbol;
            move.inputs = {owner_value(move.owner, node.origin)};
            return add(std::move(move));
        }
        return expression(node);
    }
    SymbolId flight_symbol(ValueId value) {
        SymbolId symbol;
        do { symbol = {0x4000000000000000ULL + next_flight_++}; }
        while (locals_.contains(symbol) || parameters_.contains(symbol));
        locals_.emplace(symbol, value);
        return symbol;
    }
    void hold_during_expression(ValueId value) {
        InFlight held;
        held.value = flight_symbol(value);
        if (owned_type(value_types_.at(value))) held.cleanup = held.value;
        else if (auto borrowed = borrowed_temporaries_.find(value);
                 borrowed != borrowed_temporaries_.end()) {
            held.cleanup = flight_symbol(borrowed->second);
            held.borrowed_temporary = true;
        }
        if (auto root = borrowed_roots_.find(value); root != borrowed_roots_.end()) {
            held.borrowed_root = root->second.first;
            held.root_pointer = root->second.second == value ? held.value :
                                flight_symbol(root->second.second);
            held.mutable_borrow = borrow_types_.at(value_types_.at(value)).mutable_borrow;
        }
        in_flight_.push_back(std::move(held));
    }
    void refresh_in_flight(std::vector<ValueId>& inputs, size_t first) const {
        for (size_t i = 0; i < inputs.size(); ++i)
            inputs[i] = locals_.at(in_flight_.at(first + i).value);
    }
    void drop_borrowed_temporaries(size_t first, SourceOrigin origin) {
        std::set<ValueId> cleaned;
        for (size_t i = first; i < in_flight_.size(); ++i) {
            const auto& held = in_flight_[i];
            if (held.borrowed_temporary && held.cleanup) {
                ValueId value = locals_.at(*held.cleanup);
                if (cleaned.insert(value).second) drop_value(value, origin);
            }
        }
    }
    void release_in_flight(size_t first) {
        for (size_t i = first; i < in_flight_.size(); ++i) {
            locals_.erase(in_flight_[i].value);
            if (in_flight_[i].cleanup && *in_flight_[i].cleanup != in_flight_[i].value)
                locals_.erase(*in_flight_[i].cleanup);
            if (in_flight_[i].root_pointer && *in_flight_[i].root_pointer != in_flight_[i].value)
                locals_.erase(*in_flight_[i].root_pointer);
        }
        in_flight_.resize(first);
    }
    ValueId owner_value(SymbolId symbol, SourceOrigin origin) {
        if (auto local = locals_.find(symbol); local != locals_.end()) return local->second;
        auto parameter = parameters_.find(symbol);
        if (parameter == parameters_.end()) throw std::logic_error("cleanup owner has no value");
        MirOperation load;
        load.kind = MirOpKind::ParameterLoad;
        load.type = active_->parameters[parameter->second].type;
        load.origin = std::move(origin);
        load.parameter_index = parameter->second;
        return add(std::move(load));
    }
    void cleanup_scopes(size_t first, const HirNode& source) {
        SourceOrigin origin = source.origin;
        origin.synthetic_from = source.id;
        origin.synthetic_pass = "owned-cleanup";
        for (size_t depth = ownership_scopes_.size(); depth > first; --depth)
            for (auto it = ownership_scopes_[depth - 1].rbegin();
                 it != ownership_scopes_[depth - 1].rend(); ++it)
                drop_value(owner_value(*it, origin), origin, *it);
    }
    SourceOrigin check_origin(const HirNode& node) const {
        SourceOrigin origin = node.origin;
        origin.synthetic_from = node.id;
        origin.synthetic_pass = "m0-mir-lowering";
        return origin;
    }
    ValueId boolean(bool value, SourceOrigin origin) {
        MirOperation constant;
        constant.kind = MirOpKind::Constant;
        constant.type = bool_type();
        constant.origin = std::move(origin);
        constant.magnitude = value ? 1 : 0;
        return add(std::move(constant));
    }
    ValueId place_borrow(const HirNode& place, bool mut) {
        TypeId base = checked_type(place);
        TypeId target = SemanticModel::intern_type((mut ? "&mut " : "&") +
            (scalar_from_id(base) ? std::string(scalar_name(*scalar_from_id(base))) :
             base == text_type() ? std::string("Text") :
             semantic_.record_layout(base) ? semantic_.record_layout(base)->name :
             semantic_.enum_layout(base) ? semantic_.enum_layout(base)->name :
             semantic_.array_layout(base) ? semantic_.array_layout(base)->name : std::string("")));
        if (!borrow_types_.contains(target)) throw std::logic_error("borrow place type is unavailable");
        if (place.kind == HirKind::Name && place.resolved_symbol) {
            if (auto parameter = parameters_.find(*place.resolved_symbol); parameter != parameters_.end()) {
                MirOperation load;
                load.kind = MirOpKind::ParameterLoad;
                load.type = active_->parameters[parameter->second].type;
                load.origin = place.origin;
                load.parameter_index = parameter->second;
                ValueId pointer = add(std::move(load));
                if (!borrow_types_.contains(value_types_.at(pointer))) {
                    MirOperation borrow;
                    borrow.kind = MirOpKind::Borrow;
                    borrow.type = target;
                    borrow.origin = place.origin;
                    borrow.inputs = {pointer};
                    return add(std::move(borrow));
                }
                if (value_types_.at(pointer) == target) return pointer;
                MirOperation reborrow;
                reborrow.kind = MirOpKind::Borrow;
                reborrow.type = target;
                reborrow.origin = place.origin;
                reborrow.inputs = {pointer};
                return add(std::move(reborrow));
            }
            if (auto local = locals_.find(*place.resolved_symbol); local != locals_.end()) {
                MirOperation borrow;
                borrow.kind = MirOpKind::Borrow;
                borrow.type = target;
                borrow.origin = place.origin;
                borrow.inputs = {local->second};
                ValueId pointer = add(std::move(borrow));
                borrowed_roots_[pointer] = {*place.resolved_symbol, pointer};
                return pointer;
            }
        }
        if (place.kind == HirKind::FieldAccess && place.children.size() == 1) {
            const auto& parent = semantic_.node(place.children[0]);
            ValueId owner = place_borrow(parent, mut);
            MirOperation field;
            field.kind = MirOpKind::FieldBorrow;
            field.type = target;
            field.origin = place.origin;
            field.inputs = {owner};
            field.field_name = place.name;
            ValueId pointer = add(std::move(field));
            if (auto root = borrowed_roots_.find(owner); root != borrowed_roots_.end())
                borrowed_roots_[pointer] = root->second;
            if (auto temporary = borrowed_temporaries_.find(owner);
                temporary != borrowed_temporaries_.end())
                borrowed_temporaries_[pointer] = temporary->second;
            return pointer;
        }
        if (mut) throw std::logic_error("mutable borrow lacks place");
        ValueId temporary = expression(place);
        MirOperation borrow;
        borrow.kind = MirOpKind::Borrow;
        borrow.type = target;
        borrow.origin = place.origin;
        borrow.inputs = {temporary};
        ValueId pointer = add(std::move(borrow));
        if (owned_type(value_types_.at(temporary))) borrowed_temporaries_[pointer] = temporary;
        return pointer;
    }
    ValueId expression(const HirNode& node) {
        if (node.kind == HirKind::Group) return expression(only_child(node));
        if (node.kind == HirKind::Try) {
            const HirNode& source = only_child(node);
            TypeId source_type = checked_type(source);
            const HirEnumLayout* input = semantic_.enum_layout(source_type);
            const HirEnumLayout* output = semantic_.enum_layout(active_->result_type);
            if (!input || !output || input->variants.size() != 2 || output->variants.size() != 2 ||
                input->variants[0].name != "Ok" || input->variants[1].name != "Err" ||
                output->variants[1].payload != input->variants[1].payload)
                throw std::logic_error("checked Result propagation has invalid layout");
            ValueId selected = consuming_subject(source);
            auto outer = locals_;
            SymbolId temporary{~static_cast<uint64_t>(node.id.value)};
            locals_.emplace(temporary, selected);
            auto incoming = locals_;
            MirOperation tag;
            tag.kind = MirOpKind::EnumTag;
            tag.type = scalar_id(ScalarType::U32);
            tag.origin = node.origin;
            tag.inputs = {selected};
            ValueId actual_tag = add(std::move(tag));
            MirOperation zero;
            zero.kind = MirOpKind::Constant;
            zero.type = scalar_id(ScalarType::U32);
            zero.origin = node.origin;
            ValueId ok_tag = add(std::move(zero));
            MirOperation compare;
            compare.kind = MirOpKind::Compare;
            compare.type = bool_type();
            compare.origin = node.origin;
            compare.arithmetic_op = "==";
            compare.inputs = {actual_tag, ok_tag};
            ValueId is_ok = add(std::move(compare));
            auto yes = with_locals(incoming, node.origin);
            auto no = with_locals(incoming, node.origin);
            MirTerminator branch;
            branch.kind = MirTerminatorKind::Branch;
            branch.origin = node.origin;
            branch.value = is_ok;
            branch.true_target = yes.id;
            branch.false_target = no.id;
            branch.true_arguments = arguments(incoming, incoming);
            branch.false_arguments = branch.true_arguments;
            block().terminator = std::move(branch);

            current_ = no.id;
            locals_ = no.locals;
            MirOperation error;
            error.kind = MirOpKind::EnumPayload;
            error.type = input->variants[1].payload[0];
            error.origin = node.origin;
            error.inputs = {locals_.at(temporary)};
            error.field_name = "Err";
            ValueId error_value = add(std::move(error));
            MirOperation propagate;
            propagate.kind = MirOpKind::EnumConstruct;
            propagate.type = active_->result_type;
            propagate.origin = node.origin;
            propagate.field_name = "Err";
            propagate.inputs = {error_value};
            ValueId result = add(std::move(propagate));
            std::set<ValueId> released;
            for (auto it = in_flight_.rbegin(); it != in_flight_.rend(); ++it)
                if (it->cleanup) {
                    ValueId value = locals_.at(*it->cleanup);
                    if (released.insert(value).second) drop_value(value, node.origin);
                }
            cleanup_scopes(0, node);
            MirTerminator ret;
            ret.kind = MirTerminatorKind::Return;
            ret.origin = node.origin;
            ret.value = result;
            block().terminator = std::move(ret);

            current_ = yes.id;
            locals_ = yes.locals;
            MirOperation okay;
            okay.kind = MirOpKind::EnumPayload;
            okay.type = checked_type(node);
            okay.origin = node.origin;
            okay.inputs = {locals_.at(temporary)};
            okay.field_name = "Ok";
            ValueId payload = add(std::move(okay));
            auto join = with_locals(outer, node.origin);
            ValueId unwrapped = parameter(join.id, checked_type(node), node.origin);
            jump(join.id, outer, node.origin, payload);
            current_ = join.id;
            locals_ = std::move(join.locals);
            return unwrapped;
        }
        if (node.kind == HirKind::ArrayExpression) {
            size_t held = in_flight_.size();
            MirOperation op;
            op.kind = MirOpKind::ArrayConstruct;
            op.type = checked_type(node);
            op.origin = node.origin;
            for (NodeId child : node.children) {
                ValueId value = expression(semantic_.node(child));
                op.inputs.push_back(value);
                hold_during_expression(value);
            }
            refresh_in_flight(op.inputs, held);
            ValueId result = add(std::move(op));
            release_in_flight(held);
            return result;
        }
        if (node.kind == HirKind::Index) {
            if (node.children.size() != 2) throw std::logic_error("invalid array index HIR");
            size_t held = in_flight_.size();
            ValueId array = place_borrow(semantic_.node(node.children[0]), false);
            hold_during_expression(array);
            ValueId index = expression(semantic_.node(node.children[1]));
            MirOperation op;
            op.kind = MirOpKind::ArrayGet;
            op.type = checked_type(node);
            op.origin = node.origin;
            op.inputs = {array, index};
            hold_during_expression(index);
            refresh_in_flight(op.inputs, held);
            ValueId result = add(std::move(op));
            drop_borrowed_temporaries(held, node.origin);
            release_in_flight(held);
            return result;
        }
        if (node.kind == HirKind::Literal) {
            TypeId type = checked_type(node);
            if (type == text_type()) {
                MirOperation op;
                op.kind = MirOpKind::Constant;
                op.type = type;
                op.origin = node.origin;
                op.text_bytes = node.name;
                return add(std::move(op));
            }
            auto scalar = *scalar_from_id(type);
            auto spelling = std::string_view(source_.bytes()).substr(
                node.origin.span.start, node.origin.span.end - node.origin.span.start);
            MirOperation op;
            op.kind = MirOpKind::Constant;
            op.type = type;
            op.origin = node.origin;
            if (scalar == ScalarType::Bool) op.magnitude = spelling == "true" ? 1 : 0;
            else if (scalar == ScalarType::Unit) op.magnitude = 0;
            else if (floating_type(scalar)) {
                for (char c : spelling) if (c != '_') op.float_spelling += c;
            }
            else op.magnitude = magnitude(spelling, node.origin.span);
            return add(std::move(op));
        }
        if (node.kind == HirKind::Name) {
            if (node.type) {
                const auto* layout = semantic_.enum_layout(*node.type);
                if (layout && layout->builtin && !node.resolved_symbol) {
                    MirOperation construct;
                    construct.kind = MirOpKind::EnumConstruct;
                    construct.type = *node.type;
                    construct.origin = node.origin;
                    construct.field_name = node.name;
                    return add(std::move(construct));
                }
            }
            if (!node.resolved_symbol) throw std::logic_error("M0 HIR name is unresolved");
            if (auto constant = semantic_.constant_value(*node.resolved_symbol)) {
                MirOperation op;
                op.kind = MirOpKind::Constant;
                op.type = checked_type(node);
                op.origin = node.origin;
                auto scalar = *scalar_from_id(op.type);
                if (scalar == ScalarType::Bool) op.magnitude = constant->boolean ? 1 : 0;
                else if (floating_type(scalar)) {
                    char buffer[64];
                    std::to_chars_result formatted;
                    if (scalar == ScalarType::F32)
                        formatted = std::to_chars(buffer, buffer + sizeof buffer,
                            static_cast<float>(constant->floating), std::chars_format::general,
                            std::numeric_limits<float>::max_digits10);
                    else formatted = std::to_chars(buffer, buffer + sizeof buffer,
                            constant->floating, std::chars_format::general,
                            std::numeric_limits<double>::max_digits10);
                    if (formatted.ec != std::errc{}) throw std::logic_error("cannot format float constant");
                    op.float_spelling.assign(buffer, formatted.ptr);
                    if (op.float_spelling.find_first_of(".eE") == std::string::npos)
                        op.float_spelling += ".0";
                } else if (signed_integer_type(scalar)) {
                    int64_t value = constant->signed_integer;
                    if (value == -static_cast<int64_t>(max_positive(op.type)) - 1) {
                        op.minimum_literal = true;
                    } else if (value < 0) {
                        op.negative_literal = true;
                        op.magnitude = uint64_t{0} - static_cast<uint64_t>(value);
                    } else op.magnitude = static_cast<uint64_t>(value);
                } else op.magnitude = constant->unsigned_integer;
                return add(std::move(op));
            }
            auto found = parameters_.find(*node.resolved_symbol);
            if (found == parameters_.end()) {
                auto local = locals_.find(*node.resolved_symbol);
                if (local == locals_.end()) throw std::logic_error("M0 HIR name is not an available local");
                MirOperation copy;
                copy.kind = MirOpKind::Copy;
                copy.type = checked_type(node);
                copy.origin = node.origin;
                copy.inputs = {local->second};
                return add(std::move(copy));
            }
            MirOperation op;
            op.kind = MirOpKind::ParameterLoad;
            op.type = active_->parameters[found->second].type;
            op.origin = node.origin;
            op.parameter_index = found->second;
            ValueId value = add(std::move(op));
            if (borrow_types_.contains(value_types_.at(value)) &&
                borrow_types_.contains(checked_type(node)) && checked_type(node) != value_types_.at(value)) {
                MirOperation reborrow;
                reborrow.kind = MirOpKind::Borrow;
                reborrow.type = checked_type(node);
                reborrow.origin = node.origin;
                reborrow.inputs = {value};
                return add(std::move(reborrow));
            }
            if (borrow_types_.contains(value_types_.at(value)) && checked_type(node) != value_types_.at(value)) {
                MirOperation deref;
                deref.kind = MirOpKind::Deref;
                deref.type = checked_type(node);
                deref.origin = node.origin;
                deref.inputs = {value};
                return add(std::move(deref));
            }
            return value;
        }
        if (node.kind == HirKind::RecordExpression) {
            size_t held = in_flight_.size();
            MirOperation construct;
            construct.kind = MirOpKind::RecordConstruct;
            construct.type = checked_type(node);
            construct.origin = node.origin;
            for (NodeId child_id : node.children) {
                const auto& field = semantic_.node(child_id);
                if (field.kind != HirKind::Field || field.children.size() != 1)
                    throw std::logic_error("invalid checked HIR record field");
                construct.field_names.push_back(field.name);
                ValueId value = expression(semantic_.node(field.children[0]));
                construct.inputs.push_back(value);
                hold_during_expression(value);
            }
            refresh_in_flight(construct.inputs, held);
            ValueId record = add(std::move(construct));
            release_in_flight(held);
            return record;
        }
        if (node.kind == HirKind::Call && node.type && !node.children.empty()) {
            const auto* layout = semantic_.enum_layout(*node.type);
            const auto& callee = semantic_.node(node.children[0]);
            if (layout && layout->builtin && callee.kind == HirKind::Name &&
                std::any_of(layout->variants.begin(), layout->variants.end(),
                    [&](const HirEnumVariant& item) { return item.name == callee.name; })) {
                size_t held = in_flight_.size();
                MirOperation construct;
                construct.kind = MirOpKind::EnumConstruct;
                construct.type = *node.type;
                construct.origin = node.origin;
                construct.field_name = callee.name;
                for (size_t i = 1; i < node.children.size(); ++i) {
                    ValueId value = expression(semantic_.node(node.children[i]));
                    construct.inputs.push_back(value);
                    hold_during_expression(value);
                }
                refresh_in_flight(construct.inputs, held);
                ValueId result = add(std::move(construct));
                release_in_flight(held);
                return result;
            }
        }
        const HirNode* variant_node = nullptr;
        if (node.kind == HirKind::FieldAccess) variant_node = &node;
        else if (node.kind == HirKind::Call && !node.children.empty()) {
            const auto& callee = semantic_.node(node.children[0]);
            if (callee.kind == HirKind::FieldAccess) variant_node = &callee;
        }
        if (variant_node && node.type && semantic_.enum_layout(*node.type) &&
            variant_node->children.size() == 1 &&
            semantic_.node(variant_node->children[0]).kind == HirKind::Name &&
            semantic_.enum_layout(semantic_.node(variant_node->children[0]).name)) {
            size_t held = in_flight_.size();
            const HirNode& variant = *variant_node;
            MirOperation construct;
            construct.kind = MirOpKind::EnumConstruct;
            construct.type = *node.type;
            construct.origin = node.origin;
            construct.field_name = variant.name;
            if (node.kind == HirKind::Call)
                for (size_t i = 1; i < node.children.size(); ++i) {
                    ValueId value = expression(semantic_.node(node.children[i]));
                    construct.inputs.push_back(value);
                    hold_during_expression(value);
                }
            refresh_in_flight(construct.inputs, held);
            ValueId result = add(std::move(construct));
            release_in_flight(held);
            return result;
        }
        if (node.kind == HirKind::FieldAccess) {
            if (node.children.size() != 1) throw std::logic_error("invalid HIR field access");
            const HirNode* root = &node;
            while (root->kind == HirKind::FieldAccess && root->children.size() == 1)
                root = &semantic_.node(root->children[0]);
            if (root->kind == HirKind::Name && root->resolved_symbol) {
                auto parameter = parameters_.find(*root->resolved_symbol);
                if (parameter != parameters_.end() &&
                    borrow_types_.contains(active_->parameters[parameter->second].type)) {
                    ValueId pointer = place_borrow(node, false);
                    MirOperation load;
                    load.kind = MirOpKind::Deref;
                    load.type = checked_type(node);
                    load.origin = node.origin;
                    load.inputs = {pointer};
                    return add(std::move(load));
                }
            }
            MirOperation field;
            field.kind = MirOpKind::RecordField;
            field.type = checked_type(node);
            field.origin = node.origin;
            field.inputs = {expression(semantic_.node(node.children[0]))};
            field.field_name = node.name;
            return add(std::move(field));
        }
        if (node.kind == HirKind::Unary) {
            if (node.name == "&" || node.name == "&mut") {
                const auto& child = only_child(node);
                ValueId pointer = place_borrow(child, node.name == "&mut");
                if (value_types_.at(pointer) != checked_type(node))
                    throw std::logic_error("borrow place annotation mismatch");
                return pointer;
            }
            if (node.name == "move") {
                MirOperation move;
                move.kind = MirOpKind::Move;
                move.type = checked_type(node);
                move.origin = node.origin;
                const auto& place = only_child(node);
                if (owned_type(move.type)) {
                    if (place.kind != HirKind::Name || !place.resolved_symbol)
                        throw std::logic_error("owned MIR move lacks whole place");
                    move.owner = *place.resolved_symbol;
                    move.inputs = {owner_value(move.owner, place.origin)};
                } else move.inputs = {expression(place)};
                return add(std::move(move));
            }
            if (node.name != "-" && node.name != "~" && node.name != "!")
                throw std::logic_error("unsupported MIR unary operation");
            const auto& child = only_child(node);
            TypeId type = checked_type(node);
            if (node.name == "!") {
                MirOperation op;
                op.kind = MirOpKind::Unary;
                op.type = type;
                op.origin = node.origin;
                op.inputs = {expression(child)};
                op.arithmetic_op = "!";
                return add(std::move(op));
            }
            if (floating_mir_type(type)) {
                MirOperation op;
                op.kind = MirOpKind::Unary;
                op.type = type;
                op.origin = node.origin;
                op.inputs = {expression(child)};
                op.arithmetic_op = "-";
                return add(std::move(op));
            }
            const HirNode* literal = &child;
            while (literal->kind == HirKind::Group) literal = &only_child(*literal);
            if (node.name == "-" && literal->kind == HirKind::Literal) {
                auto spelling = std::string_view(source_.bytes()).substr(
                    literal->origin.span.start, literal->origin.span.end - literal->origin.span.start);
                if (magnitude(spelling, literal->origin.span) == max_positive(type) + 1) {
                    MirOperation minimum;
                    minimum.kind = MirOpKind::Constant;
                    minimum.type = type;
                    minimum.origin = node.origin;
                    minimum.minimum_literal = true;
                    return add(std::move(minimum));
                }
                if (type != i32_type() && type != i64_type()) {
                    MirOperation negative;
                    negative.kind = MirOpKind::Constant;
                    negative.type = type;
                    negative.origin = node.origin;
                    negative.magnitude = magnitude(spelling, literal->origin.span);
                    negative.negative_literal = true;
                    return add(std::move(negative));
                }
            }
            ValueId input = expression(child);
            if (node.name == "~") {
                MirOperation op;
                op.kind = MirOpKind::Unary;
                op.type = type;
                op.origin = node.origin;
                op.inputs = {input};
                op.arithmetic_op = "~";
                return add(std::move(op));
            }
            MirOperation check;
            check.kind = MirOpKind::Check;
            check.type = type;
            check.origin = check_origin(node);
            check.inputs = {input};
            check.arithmetic_op = "-";
            add(std::move(check));
            MirOperation op;
            op.kind = MirOpKind::Unary;
            op.type = type;
            op.origin = node.origin;
            op.inputs = {input};
            op.arithmetic_op = "-";
            return add(std::move(op));
        }
        if (node.kind == HirKind::Binary) {
            if (node.name == "&&" || node.name == "||") {
                if (node.children.size() != 2 || checked_type(node) != bool_type())
                    throw std::logic_error("invalid Bool HIR operation");
                ValueId left = expression(semantic_.node(node.children[0]));
                const auto& right = semantic_.node(node.children[1]);
                if (node.name == "&&")
                    return select_value(left, bool_type(), node.origin,
                        [&] { return expression(right); },
                        [&] { return boolean(false, node.origin); });
                return select_value(left, bool_type(), node.origin,
                    [&] { return boolean(true, node.origin); },
                    [&] { return expression(right); });
            }
            if (node.children.size() != 2 || (!checked_binary(node.name) &&
                !bitwise_binary(node.name) && !comparison_op(node.name)))
                throw std::logic_error("unsupported M0 MIR binary operation");
            size_t held = in_flight_.size();
            ValueId left = expression(semantic_.node(node.children[0]));
            hold_during_expression(left);
            ValueId right = expression(semantic_.node(node.children[1]));
            left = locals_.at(in_flight_[held].value);
            release_in_flight(held);
            TypeId type = checked_type(node);
            if (comparison_op(node.name)) {
                MirOperation op;
                op.kind = MirOpKind::Compare;
                op.type = type;
                op.origin = node.origin;
                op.inputs = {left, right};
                op.arithmetic_op = node.name;
                return add(std::move(op));
            }
            if (integer_mir_type(type) && checked_binary(node.name)) {
                MirOperation check;
                check.kind = MirOpKind::Check;
                check.type = type;
                check.origin = check_origin(node);
                check.inputs = {left, right};
                check.arithmetic_op = node.name;
                add(std::move(check));
            }
            MirOperation op;
            op.kind = MirOpKind::Binary;
            op.type = type;
            op.origin = node.origin;
            op.inputs = {left, right};
            op.arithmetic_op = node.name;
            return add(std::move(op));
        }
        if (node.kind == HirKind::IfExpression) {
            if (node.children.size() != 3) throw std::logic_error("invalid HIR if expression");
            ValueId condition = expression(semantic_.node(node.children[0]));
            const auto& yes = semantic_.node(node.children[1]);
            const auto& no = semantic_.node(node.children[2]);
            return select_value(condition, checked_type(node), node.origin,
                [&] { return expression(yes); }, [&] { return expression(no); });
        }
        if (node.kind == HirKind::Call) {
            if (node.name == "panic")
                throw std::logic_error("panic must be a diverging statement");
            if (node.children.empty()) throw std::logic_error("MIR call has no callee");
            if (node.name == "result_discard") {
                if (node.children.size() != 3) throw std::logic_error("invalid Result discard");
                ValueId discarded = consuming_subject(semantic_.node(node.children[1]));
                if (owned_type(value_types_.at(discarded))) drop_value(discarded, node.origin);
                MirOperation unit;
                unit.kind = MirOpKind::Constant;
                unit.type = scalar_id(ScalarType::Unit);
                unit.origin = node.origin;
                return add(std::move(unit));
            }
            if (node.name.starts_with("array_")) {
                size_t held = in_flight_.size();
                MirOperation op;
                op.kind = MirOpKind::ArrayCall;
                op.type = checked_type(node);
                op.origin = node.origin;
                op.arithmetic_op = node.name.substr(6);
                for (size_t i = 1; i < node.children.size(); ++i) {
                    ValueId value = expression(semantic_.node(node.children[i]));
                    op.inputs.push_back(value);
                    hold_during_expression(value);
                }
                refresh_in_flight(op.inputs, held);
                auto arguments = op.inputs;
                ValueId result = add(std::move(op));
                drop_borrowed_temporaries(held, node.origin);
                if (in_flight_[held].borrowed_root && in_flight_[held].mutable_borrow) {
                    MirOperation deref;
                    deref.kind = MirOpKind::Deref;
                    deref.type = value_types_.at(locals_.at(*in_flight_[held].borrowed_root));
                    deref.origin = node.origin;
                    deref.inputs = {locals_.at(*in_flight_[held].root_pointer)};
                    locals_.insert_or_assign(*in_flight_[held].borrowed_root, add(std::move(deref)));
                }
                release_in_flight(held);
                return result;
            }
            if (node.name.starts_with("text_")) {
                size_t held = in_flight_.size();
                MirOperation op;
                op.kind = MirOpKind::Text;
                op.type = checked_type(node);
                op.origin = node.origin;
                op.arithmetic_op = node.name.substr(5);
                for (size_t i = 1; i < node.children.size(); ++i) {
                    ValueId value = expression(semantic_.node(node.children[i]));
                    op.inputs.push_back(value);
                    hold_during_expression(value);
                }
                refresh_in_flight(op.inputs, held);
                ValueId result = add(std::move(op));
                drop_borrowed_temporaries(held, node.origin);
                release_in_flight(held);
                return result;
            }
            if (node.name.starts_with("console_") || node.name.starts_with("process_")) {
                size_t held = in_flight_.size();
                MirOperation op;
                op.kind = node.name.starts_with("console_") ? MirOpKind::Console : MirOpKind::Process;
                op.type = checked_type(node);
                op.origin = node.origin;
                op.arithmetic_op = node.name.substr(8);
                for (size_t i = 1; i < node.children.size(); ++i) {
                    ValueId value = expression(semantic_.node(node.children[i]));
                    op.inputs.push_back(value);
                    hold_during_expression(value);
                }
                refresh_in_flight(op.inputs, held);
                ValueId result = add(std::move(op));
                drop_borrowed_temporaries(held, node.origin);
                release_in_flight(held);
                return result;
            }
            if (node.name.starts_with("fs_")) {
                size_t held = in_flight_.size();
                MirOperation op;
                op.kind = MirOpKind::Fs;
                op.type = checked_type(node);
                op.origin = node.origin;
                op.arithmetic_op = node.name.substr(3);
                for (size_t i = 1; i < node.children.size(); ++i) {
                    ValueId value = expression(semantic_.node(node.children[i]));
                    op.inputs.push_back(value);
                    hold_during_expression(value);
                }
                refresh_in_flight(op.inputs, held);
                ValueId result = add(std::move(op));
                drop_borrowed_temporaries(held, node.origin);
                release_in_flight(held);
                return result;
            }
            if (node.name.starts_with("parse_") || node.name.starts_with("format_") ||
                (node.name.starts_with("to_") && !node.name.ends_with("_or_trap"))) {
                size_t held = in_flight_.size();
                MirOperation op;
                op.kind = node.name.starts_with("parse_") ? MirOpKind::NumParse :
                          node.name.starts_with("format_") ? MirOpKind::NumFormat :
                          MirOpKind::NumConvert;
                op.type = checked_type(node);
                op.origin = node.origin;
                op.arithmetic_op = node.name;
                for (size_t i = 1; i < node.children.size(); ++i) {
                    ValueId value = expression(semantic_.node(node.children[i]));
                    op.inputs.push_back(value);
                    hold_during_expression(value);
                }
                refresh_in_flight(op.inputs, held);
                ValueId result = add(std::move(op));
                drop_borrowed_temporaries(held, node.origin);
                release_in_flight(held);
                return result;
            }
            if (node.name.starts_with("wrapping_") || node.name.starts_with("to_")) {
                size_t held = in_flight_.size();
                MirOperation op;
                op.kind = node.name.starts_with("wrapping_") ? MirOpKind::Wrap : MirOpKind::Convert;
                op.type = checked_type(node);
                op.origin = node.origin;
                op.arithmetic_op = node.name;
                for (size_t i = 1; i < node.children.size(); ++i) {
                    ValueId value = expression(semantic_.node(node.children[i]));
                    op.inputs.push_back(value);
                    hold_during_expression(value);
                }
                refresh_in_flight(op.inputs, held);
                if (op.kind == MirOpKind::Convert) {
                    MirOperation check;
                    check.kind = MirOpKind::Check;
                    check.type = op.type;
                    check.origin = check_origin(node);
                    check.inputs = op.inputs;
                    check.arithmetic_op = "convert";
                    add(std::move(check));
                }
                ValueId result = add(std::move(op));
                release_in_flight(held);
                return result;
            }
            if (!node.resolved_symbol) throw std::logic_error("MIR call is unresolved");
            size_t held = in_flight_.size();
            MirOperation op;
            op.kind = MirOpKind::Call;
            op.type = checked_type(node);
            op.origin = node.origin;
            op.callee = *node.resolved_symbol;
            const auto& signature = signatures_.at(*node.resolved_symbol);
            for (size_t i = 1; i < node.children.size(); ++i) {
                const auto& argument = semantic_.node(node.children[i]);
                ValueId value = expression(argument);
                if (value_types_.at(value) != signature.at(i - 1))
                    throw std::logic_error("checked borrow argument type mismatch");
                op.inputs.push_back(value);
                hold_during_expression(value);
            }
            refresh_in_flight(op.inputs, held);
            auto call_arguments = op.inputs;
            ValueId result = add(std::move(op));
            drop_borrowed_temporaries(held, node.origin);
            for (size_t i = 0; i < call_arguments.size(); ++i) {
                const auto& root = in_flight_[held + i];
                if (!root.borrowed_root || !root.mutable_borrow) continue;
                MirOperation deref;
                deref.kind = MirOpKind::Deref;
                deref.type = value_types_.at(locals_.at(*root.borrowed_root));
                deref.origin = node.origin;
                deref.inputs = {locals_.at(*root.root_pointer)};
                locals_.insert_or_assign(*root.borrowed_root, add(std::move(deref)));
            }
            release_in_flight(held);
            return result;
        }
        throw std::logic_error("unsupported M0 HIR expression in MIR lowerer");
    }

    bool conditional(const HirNode& node) {
        if (node.kind != HirKind::IfStatement || node.children.size() < 2 ||
            node.children.size() > 3)
            throw std::logic_error("invalid HIR if statement");
        ValueId condition = expression(semantic_.node(node.children[0]));
        auto incoming = locals_;
        auto yes_block = with_locals(incoming, node.origin);
        auto no_block = with_locals(incoming, node.origin);
        MirTerminator branch;
        branch.kind = MirTerminatorKind::Branch;
        branch.origin = node.origin;
        branch.value = condition;
        branch.true_target = yes_block.id;
        branch.false_target = no_block.id;
        branch.true_arguments = arguments(incoming, incoming);
        branch.false_arguments = branch.true_arguments;
        block().terminator = std::move(branch);

        current_ = yes_block.id;
        locals_ = yes_block.locals;
        bool yes_returns = statements(semantic_.node(node.children[1]));
        BlockId yes_end = current_;
        auto yes_locals = locals_;

        current_ = no_block.id;
        locals_ = no_block.locals;
        bool no_returns = false;
        if (node.children.size() == 3) {
            const auto& alternate = semantic_.node(node.children[2]);
            no_returns = alternate.kind == HirKind::IfStatement ? conditional(alternate) :
                         statements(alternate);
        }
        BlockId no_end = current_;
        auto no_locals = locals_;
        if (yes_returns && no_returns) return true;

        auto join = with_locals(incoming, node.origin);
        if (!yes_returns) {
            current_ = yes_end;
            locals_ = yes_locals;
            jump(join.id, incoming, node.origin);
        }
        if (!no_returns) {
            current_ = no_end;
            locals_ = no_locals;
            jump(join.id, incoming, node.origin);
        }
        current_ = join.id;
        locals_ = std::move(join.locals);
        return false;
    }

    void while_loop(const HirNode& node) {
        if (node.children.size() != 2) throw std::logic_error("invalid HIR while loop");
        auto outer = locals_;
        auto header = with_locals(outer, node.origin);
        jump(header.id, outer, node.origin);
        current_ = header.id;
        locals_ = header.locals;
        ValueId condition = expression(semantic_.node(node.children[0]));
        auto at_condition = locals_;
        auto body = with_locals(outer, node.origin);
        auto exit = with_locals(outer, node.origin);
        MirTerminator branch;
        branch.kind = MirTerminatorKind::Branch;
        branch.origin = node.origin;
        branch.value = condition;
        branch.true_target = body.id;
        branch.false_target = exit.id;
        branch.true_arguments = arguments(at_condition, outer);
        branch.false_arguments = branch.true_arguments;
        block().terminator = std::move(branch);

        loops_.push_back({header.id, exit.id, outer, outer, ownership_scopes_.size()});
        current_ = body.id;
        locals_ = body.locals;
        bool terminated = statements(semantic_.node(node.children[1]));
        if (!terminated) jump(header.id, outer, node.origin);
        loops_.pop_back();
        current_ = exit.id;
        locals_ = std::move(exit.locals);
    }

    void for_loop(const HirNode& node) {
        if (node.children.size() != 3 || !node.resolved_symbol || !node.type ||
            !integer_mir_type(*node.type))
            throw std::logic_error("invalid checked HIR for loop");
        size_t held = in_flight_.size();
        ValueId start = expression(semantic_.node(node.children[0]));
        hold_during_expression(start);
        ValueId end = expression(semantic_.node(node.children[1]));
        start = locals_.at(in_flight_[held].value);
        release_in_flight(held);
        auto outer = locals_;
        SymbolId iterator = *node.resolved_symbol;
        // Hidden range end travels through the same block-parameter machinery as locals.
        SymbolId end_symbol{~static_cast<uint64_t>(node.id.value)};
        if (outer.contains(iterator) || outer.contains(end_symbol) || iterator == end_symbol)
            throw std::logic_error("MIR loop symbol collision");
        auto header_shape = outer;
        header_shape.emplace(iterator, start);
        header_shape.emplace(end_symbol, end);
        auto header = with_locals(header_shape, node.origin);
        locals_ = header_shape;
        jump(header.id, header_shape, node.origin);
        current_ = header.id;
        locals_ = header.locals;

        MirOperation compare;
        compare.kind = MirOpKind::Compare;
        compare.type = bool_type();
        compare.origin = node.origin;
        compare.inputs = {locals_.at(iterator), locals_.at(end_symbol)};
        compare.arithmetic_op = "<";
        ValueId condition = add(std::move(compare));
        auto body = with_locals(header_shape, node.origin);
        auto increment = with_locals(header_shape, node.origin);
        auto exit = with_locals(outer, node.origin);
        MirTerminator branch;
        branch.kind = MirTerminatorKind::Branch;
        branch.origin = node.origin;
        branch.value = condition;
        branch.true_target = body.id;
        branch.false_target = exit.id;
        branch.true_arguments = arguments(locals_, header_shape);
        branch.false_arguments = arguments(locals_, outer);
        block().terminator = std::move(branch);

        loops_.push_back({increment.id, exit.id, header_shape, outer, ownership_scopes_.size()});
        current_ = body.id;
        locals_ = body.locals;
        bool terminated = statements(semantic_.node(node.children[2]));
        if (!terminated) jump(increment.id, header_shape, node.origin);
        loops_.pop_back();

        current_ = increment.id;
        locals_ = increment.locals;
        MirOperation one;
        one.kind = MirOpKind::Constant;
        one.type = *node.type;
        one.origin = node.origin;
        one.magnitude = 1;
        ValueId increment_by = add(std::move(one));
        MirOperation check;
        check.kind = MirOpKind::Check;
        check.type = *node.type;
        check.origin = check_origin(node);
        check.inputs = {locals_.at(iterator), increment_by};
        check.arithmetic_op = "+";
        add(std::move(check));
        MirOperation add_one;
        add_one.kind = MirOpKind::Binary;
        add_one.type = *node.type;
        add_one.origin = node.origin;
        add_one.inputs = {locals_.at(iterator), increment_by};
        add_one.arithmetic_op = "+";
        locals_.insert_or_assign(iterator, add(std::move(add_one)));
        jump(header.id, header_shape, node.origin);
        current_ = exit.id;
        locals_ = std::move(exit.locals);
    }

    ValueId pattern_constant(const HirNode& pattern, TypeId subject) {
        MirOperation op;
        op.kind = MirOpKind::Constant;
        op.type = subject;
        op.origin = pattern.origin;
        if (subject == bool_type()) {
            op.magnitude = pattern.name == "true" ? 1 : 0;
        } else {
            std::string_view spelling = pattern.name;
            bool negative = spelling.starts_with("-");
            if (negative) spelling.remove_prefix(1);
            auto parsed = std::from_chars(spelling.data(), spelling.data() + spelling.size(), op.magnitude);
            if (parsed.ec != std::errc{} || parsed.ptr != spelling.data() + spelling.size())
                throw std::logic_error("invalid checked scalar pattern");
            if (negative && op.magnitude == max_positive(subject) + 1) {
                op.magnitude = 0;
                op.minimum_literal = true;
            } else op.negative_literal = negative;
        }
        return add(std::move(op));
    }

    bool match_statement(const HirNode& node) {
        if (node.children.size() < 2) throw std::logic_error("invalid checked HIR match");
        const auto& subject = semantic_.node(node.children.front());
        ValueId selected = node.name == "move" ? consuming_subject(subject) : expression(subject);
        TypeId subject_type = checked_type(subject);
        const HirEnumLayout* enum_layout = semantic_.enum_layout(subject_type);
        auto outer = locals_;
        SymbolId subject_symbol{~static_cast<uint64_t>(node.id.value)};
        if (outer.contains(subject_symbol)) throw std::logic_error("MIR match symbol collision");
        locals_.emplace(subject_symbol, selected);
        auto incoming = locals_;
        struct Alive { BlockId end; std::map<SymbolId, ValueId> locals; };
        std::vector<Alive> alive;
        for (size_t i = 1; i < node.children.size(); ++i) {
            const auto& arm = semantic_.node(node.children[i]);
            if (arm.kind != HirKind::MatchArm || arm.children.size() != 2)
                throw std::logic_error("invalid HIR match arm");
            const auto& pattern = semantic_.node(arm.children[0]);
            auto body = with_locals(incoming, arm.origin);
            if ((!enum_layout && i + 1 == node.children.size()) || pattern.name == "_") {
                jump(body.id, incoming, arm.origin);
            } else {
                ValueId literal;
                if (enum_layout) {
                    std::string_view qualified = pattern.name;
                    auto dot = qualified.find('.');
                    std::string_view variant_name = enum_layout->builtin &&
                        enum_layout->name != "NumericError" &&
                        enum_layout->name != "Utf8Error" ? qualified :
                        (dot == std::string_view::npos ? std::string_view{} : qualified.substr(dot + 1));
                    if (variant_name.empty()) throw std::logic_error("invalid checked enum pattern");
                    auto variant = std::find_if(enum_layout->variants.begin(), enum_layout->variants.end(),
                        [&](const HirEnumVariant& item) { return item.name == variant_name; });
                    if (variant == enum_layout->variants.end()) throw std::logic_error("unknown checked enum variant");
                    MirOperation tag_value;
                    tag_value.kind = MirOpKind::Constant;
                    tag_value.type = scalar_id(ScalarType::U32);
                    tag_value.origin = pattern.origin;
                    tag_value.magnitude = static_cast<size_t>(variant - enum_layout->variants.begin());
                    literal = add(std::move(tag_value));
                } else literal = pattern_constant(pattern, subject_type);
                MirOperation compare;
                compare.kind = MirOpKind::Compare;
                compare.type = bool_type();
                compare.origin = pattern.origin;
                if (enum_layout) {
                    MirOperation tag;
                    tag.kind = MirOpKind::EnumTag;
                    tag.type = scalar_id(ScalarType::U32);
                    tag.origin = pattern.origin;
                    tag.inputs = {locals_.at(subject_symbol)};
                    compare.inputs = {add(std::move(tag)), literal};
                } else compare.inputs = {locals_.at(subject_symbol), literal};
                compare.arithmetic_op = "==";
                ValueId equal = add(std::move(compare));
                auto next = with_locals(incoming, arm.origin);
                MirTerminator branch;
                branch.kind = MirTerminatorKind::Branch;
                branch.origin = arm.origin;
                branch.value = equal;
                branch.true_target = body.id;
                branch.false_target = next.id;
                branch.true_arguments = arguments(locals_, incoming);
                branch.false_arguments = branch.true_arguments;
                block().terminator = std::move(branch);
                current_ = next.id;
                locals_ = next.locals;
            }
            BlockId next_test = current_;
            auto next_locals = locals_;
            current_ = body.id;
            locals_ = body.locals;
            ownership_scopes_.push_back({});
            lexical_scopes_.push_back({});
            if (enum_layout && !enum_layout->copy && pattern.name == "_")
                drop_value(locals_.at(subject_symbol), arm.origin);
            if (enum_layout && pattern.name != "_") {
                std::string variant_name = enum_layout->builtin &&
                    enum_layout->name != "NumericError" &&
                    enum_layout->name != "Utf8Error" ? pattern.name :
                    pattern.name.substr(pattern.name.find('.') + 1);
                auto variant = std::find_if(enum_layout->variants.begin(), enum_layout->variants.end(),
                    [&](const HirEnumVariant& item) { return item.name == variant_name; });
                if (variant == enum_layout->variants.end() ||
                    pattern.children.size() != variant->payload.size())
                    throw std::logic_error("invalid checked enum match payload");
                for (size_t payload_index = 0; payload_index < pattern.children.size(); ++payload_index) {
                    const auto& binding = semantic_.node(pattern.children[payload_index]);
                    MirOperation payload;
                    payload.kind = MirOpKind::EnumPayload;
                    payload.type = variant->payload[payload_index];
                    payload.origin = binding.origin;
                    payload.inputs = {locals_.at(subject_symbol)};
                    payload.field_name = variant_name;
                    payload.parameter_index = payload_index;
                    ValueId value = add(std::move(payload));
                    if (binding.name == "_") {
                        if (owned_type(value_types_.at(value))) drop_value(value, binding.origin);
                        continue;
                    }
                    if (!binding.resolved_symbol || !binding.type)
                        throw std::logic_error("unresolved enum payload binding");
                    locals_.emplace(*binding.resolved_symbol, value);
                    lexical_scopes_.back().push_back(*binding.resolved_symbol);
                    if (owned_type(value_types_.at(value))) {
                        active_->owners.push_back({*binding.resolved_symbol, value_types_.at(value),
                                                   binding.origin, false});
                        ownership_scopes_.back().push_back(*binding.resolved_symbol);
                        own(*binding.resolved_symbol, value, binding.origin);
                    }
                }
            }
            bool terminated = statements(semantic_.node(arm.children[1]));
            if (!terminated) cleanup_scopes(ownership_scopes_.size() - 1, arm);
            for (SymbolId symbol : lexical_scopes_.back()) locals_.erase(symbol);
            ownership_scopes_.pop_back();
            lexical_scopes_.pop_back();
            if (!terminated) alive.push_back({current_, locals_});
            current_ = next_test;
            locals_ = std::move(next_locals);
        }
        if (enum_layout && block().terminator.kind == MirTerminatorKind::None) {
            MirTerminator trap;
            trap.kind = MirTerminatorKind::Trap;
            trap.origin = node.origin;
            trap.message = "invalid enum tag";
            block().terminator = std::move(trap);
        }
        if (alive.empty()) return true;
        auto join = with_locals(outer, node.origin);
        for (auto& edge : alive) {
            current_ = edge.end;
            locals_ = std::move(edge.locals);
            jump(join.id, outer, node.origin);
        }
        current_ = join.id;
        locals_ = std::move(join.locals);
        return false;
    }

    bool statements(const HirNode& body) {
        if (body.kind != HirKind::Block) throw std::logic_error("MIR expected statement block");
        ownership_scopes_.push_back({});
        lexical_scopes_.push_back({});
        auto finish = [&](bool terminated) {
            if (!terminated) cleanup_scopes(ownership_scopes_.size() - 1, body);
            for (SymbolId symbol : lexical_scopes_.back()) locals_.erase(symbol);
            ownership_scopes_.pop_back();
            lexical_scopes_.pop_back();
            return terminated;
        };
        for (NodeId child_id : body.children) {
            const auto& stmt = semantic_.node(child_id);
            if (stmt.kind == HirKind::Binding) {
                if (!stmt.resolved_symbol || stmt.children.empty())
                    throw std::logic_error("MIR binding lacks initializer or symbol");
                ValueId initializer = expression(semantic_.node(stmt.children.back()));
                locals_.emplace(*stmt.resolved_symbol, initializer);
                lexical_scopes_.back().push_back(*stmt.resolved_symbol);
                if (owned_type(value_types_.at(initializer))) {
                    active_->owners.push_back({*stmt.resolved_symbol, value_types_.at(initializer),
                                               stmt.origin, false});
                    ownership_scopes_.back().push_back(*stmt.resolved_symbol);
                    own(*stmt.resolved_symbol, initializer, stmt.origin);
                }
            } else if (stmt.kind == HirKind::Assignment) {
                if (stmt.children.size() != 2)
                    throw std::logic_error("MIR assignment has wrong arity");
                const auto& target = semantic_.node(stmt.children[0]);
                if (target.kind == HirKind::Index) {
                    if (target.children.size() != 2)
                        throw std::logic_error("MIR array assignment has wrong arity");
                    size_t held = in_flight_.size();
                    ValueId pointer = place_borrow(semantic_.node(target.children[0]), true);
                    hold_during_expression(pointer);
                    ValueId index = expression(semantic_.node(target.children[1]));
                    hold_during_expression(index);
                    ValueId value = expression(semantic_.node(stmt.children[1]));
                    hold_during_expression(value);
                    MirOperation store;
                    store.kind = MirOpKind::ArraySet;
                    store.type = scalar_id(ScalarType::Unit);
                    store.origin = target.origin;
                    store.inputs = {pointer, index, value};
                    refresh_in_flight(store.inputs, held);
                    add(std::move(store));
                    release_in_flight(held);
                    continue;
                }
                if (target.kind == HirKind::FieldAccess) {
                    ValueId value = expression(semantic_.node(stmt.children[1]));
                    ValueId pointer = place_borrow(target, true);
                    if (owned_type(value_types_.at(value))) {
                        MirOperation old;
                        old.kind = MirOpKind::Deref;
                        old.type = value_types_.at(value);
                        old.origin = stmt.origin;
                        old.inputs = {pointer};
                        drop_value(add(std::move(old)), stmt.origin);
                    }
                    MirOperation store;
                    store.kind = MirOpKind::StoreRef;
                    store.type = scalar_id(ScalarType::Unit);
                    store.origin = stmt.origin;
                    store.inputs = {pointer, value};
                    add(std::move(store));
                    if (auto root = borrowed_roots_.find(pointer); root != borrowed_roots_.end()) {
                        MirOperation reload;
                        reload.kind = MirOpKind::Deref;
                        reload.type = value_types_.at(locals_.at(root->second.first));
                        reload.origin = stmt.origin;
                        reload.inputs = {root->second.second};
                        locals_.insert_or_assign(root->second.first, add(std::move(reload)));
                    }
                    continue;
                }
                if (target.kind != HirKind::Name || !target.resolved_symbol ||
                    (!locals_.contains(*target.resolved_symbol) &&
                     !parameters_.contains(*target.resolved_symbol)))
                    throw std::logic_error("MIR assignment target is not a local");
                ValueId value = expression(semantic_.node(stmt.children[1]));
                if (auto parameter = parameters_.find(*target.resolved_symbol);
                    parameter != parameters_.end()) {
                    MirOperation pointer;
                    pointer.kind = MirOpKind::ParameterLoad;
                    pointer.type = active_->parameters[parameter->second].type;
                    pointer.origin = target.origin;
                    pointer.parameter_index = parameter->second;
                    ValueId reference = add(std::move(pointer));
                    if (owned_type(value_types_.at(value))) {
                        MirOperation old;
                        old.kind = MirOpKind::Deref;
                        old.type = value_types_.at(value);
                        old.origin = stmt.origin;
                        old.inputs = {reference};
                        drop_value(add(std::move(old)), stmt.origin);
                    }
                    MirOperation store;
                    store.kind = MirOpKind::StoreRef;
                    store.type = scalar_id(ScalarType::Unit);
                    store.origin = stmt.origin;
                    store.inputs = {reference, value};
                    add(std::move(store));
                    continue;
                }
                if (owned_type(value_types_.at(value)))
                    drop_value(owner_value(*target.resolved_symbol, stmt.origin), stmt.origin,
                               *target.resolved_symbol);
                MirOperation assignment;
                assignment.kind = MirOpKind::Copy;
                assignment.type = checked_type(target);
                assignment.origin = stmt.origin;
                assignment.inputs = {value};
                locals_.insert_or_assign(*target.resolved_symbol, add(std::move(assignment)));
                if (owned_type(value_types_.at(value)))
                    own(*target.resolved_symbol, locals_.at(*target.resolved_symbol), stmt.origin);
            } else if (stmt.kind == HirKind::ExpressionStatement) {
                if (stmt.children.size() != 1)
                    throw std::logic_error("MIR expression statement has wrong arity");
                const auto& value = semantic_.node(stmt.children[0]);
                if (value.kind == HirKind::Call && value.name == "panic") {
                    if (value.children.size() != 2)
                        throw std::logic_error("MIR panic message is missing");
                    MirTerminator trap;
                    trap.kind = MirTerminatorKind::Trap;
                    trap.origin = value.origin;
                    trap.message = semantic_.node(value.children[1]).name;
                    block().terminator = std::move(trap);
                    return finish(true);
                }
                ValueId discarded = expression(value);
                if (owned_type(value_types_.at(discarded))) drop_value(discarded, stmt.origin);
            } else if (stmt.kind == HirKind::Return) {
                if (stmt.children.size() > 1)
                    throw std::logic_error("MIR return has wrong arity");
                ValueId result;
                if (stmt.children.empty()) {
                    MirOperation unit;
                    unit.kind = MirOpKind::Constant;
                    unit.type = scalar_id(ScalarType::Unit);
                    unit.origin = stmt.origin;
                    result = add(std::move(unit));
                } else result = expression(semantic_.node(stmt.children[0]));
                cleanup_scopes(0, stmt);
                MirTerminator term;
                term.kind = MirTerminatorKind::Return;
                term.origin = stmt.origin;
                term.value = result;
                block().terminator = std::move(term);
                return finish(true);
            } else if (stmt.kind == HirKind::Block) {
                if (statements(stmt)) return finish(true);
            } else if (stmt.kind == HirKind::IfStatement) {
                if (conditional(stmt)) return finish(true);
            } else if (stmt.kind == HirKind::While) {
                while_loop(stmt);
            } else if (stmt.kind == HirKind::For) {
                for_loop(stmt);
            } else if (stmt.kind == HirKind::Match) {
                if (match_statement(stmt)) return finish(true);
            } else if (stmt.kind == HirKind::Break || stmt.kind == HirKind::Continue) {
                if (loops_.empty()) throw std::logic_error("MIR loop control lacks target");
                const auto& loop = loops_.back();
                cleanup_scopes(loop.scope_depth, stmt);
                if (stmt.kind == HirKind::Break)
                    jump(loop.break_target, loop.break_shape, stmt.origin);
                else jump(loop.continue_target, loop.continue_shape, stmt.origin);
                return finish(true);
            } else throw std::logic_error("unsupported HIR statement in MIR lowerer");
        }
        return finish(false);
    }

    MirFunction function(const HirDeclaration& declaration, const HirNode& node) {
        if (!node.type) throw std::logic_error("M0 HIR function lacks result type");
        MirFunction fn;
        fn.symbol = declaration.symbol;
        fn.name = node.name;
        fn.result_type = *node.type;
        fn.origin = node.origin;
        fn.entry = {1};
        fn.blocks.push_back({{1}, {}, {}, {}});
        next_block_ = 1;
        next_value_ = 1;
        parameters_.clear();
        locals_.clear();
        value_types_.clear();
        borrowed_roots_.clear();
        borrowed_temporaries_.clear();
        in_flight_.clear();
        next_flight_ = 1;
        ownership_scopes_.clear();
        lexical_scopes_.clear();
        ownership_scopes_.push_back({});
        lexical_scopes_.push_back({});
        loops_.clear();
        active_ = &fn;
        current_ = fn.entry;
        const HirNode* body = nullptr;
        for (NodeId child_id : node.children) {
            const auto& child = semantic_.node(child_id);
            if (child.kind == HirKind::Parameter) {
                if (!child.type || !child.resolved_symbol)
                    throw std::logic_error("M0 HIR parameter lacks type or symbol");
                parameters_.emplace(*child.resolved_symbol, fn.parameters.size());
                fn.parameters.push_back({*child.resolved_symbol, child.name, *child.type, child.origin});
                if (owned_type(*child.type)) {
                    fn.owners.push_back({*child.resolved_symbol, *child.type, child.origin, true});
                    ownership_scopes_.front().push_back(*child.resolved_symbol);
                }
            } else if (child.kind == HirKind::Block) body = &child;
        }
        if (!body || !statements(*body))
            throw std::logic_error("checked HIR function body has no return statement");
        active_ = nullptr;
        return fn;
    }
};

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

std::string c_type(TypeId type, const MirProgram& program) {
    for (const auto& borrow : program.borrow_types)
        if (borrow.type == type)
            return c_type(borrow.base, program) + " *";
    auto scalar = scalar_from_id(type);
    if (scalar) return std::string(scalar_c_type(*scalar));
    if (type == text_type()) return "l001_text";
    for (const auto& array : program.arrays)
        if (array.type == type) return "l001_array_" + std::to_string(type.value);
    for (const auto& record : program.records)
        if (record.type == type) return "l001_record_" + record.name;
    for (const auto& enumeration : program.enums)
        if (enumeration.type == type)
            return enumeration.builtin ? "l001_enum_inst_" + std::to_string(type.value) :
                                         "l001_enum_" + enumeration.name;
    throw std::logic_error("C emitter received unsupported MIR type");
}

std::string suffix(TypeId type) {
    auto scalar = scalar_from_id(type);
    if (!scalar || (!integer_type(*scalar) && !floating_type(*scalar)))
        throw std::logic_error("C emitter received unsupported numeric type");
    std::string name(scalar_name(*scalar));
    for (char& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return name;
}

std::string value_name(ValueId value) { return "l001_v_" + std::to_string(value.value); }
std::string block_name(BlockId block) { return "l001_block_" + std::to_string(block.value); }
std::string function_name(std::string_view name) { return "l001_fn_" + std::string(name); }
std::string parameter_name(std::string_view name) { return "l001_param_" + std::string(name); }
std::string field_name(std::string_view name) { return "l001_field_" + std::string(name); }
std::string live_name(SymbolId symbol) { return "l001_live_" + std::to_string(symbol.value); }
std::string drop_name(TypeId type) { return "l001_drop_" + std::to_string(type.value); }

std::string constant_c(const MirOperation& op) {
    ScalarType type = *scalar_from_id(op.type);
    if (type == ScalarType::Unit || type == ScalarType::Bool) return std::to_string(op.magnitude);
    if (floating_type(type)) return op.float_spelling + (type == ScalarType::F32 ? "f" : "");
    if (op.minimum_literal) {
        switch (type) {
        case ScalarType::I8: return "INT8_MIN";
        case ScalarType::I16: return "INT16_MIN";
        case ScalarType::I32: return "INT32_MIN";
        case ScalarType::I64: return "INT64_MIN";
        default: throw std::logic_error("invalid minimum literal type");
        }
    }
    std::string macro = signed_integer_type(type) ? "INT" : "UINT";
    macro += std::to_string(integer_width(type));
    macro += "_C(" + std::to_string(op.magnitude) + ")";
    return op.negative_literal ? "-" + macro : macro;
}

std::string bytes_c(std::string_view bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result = "\"";
    for (unsigned char byte : bytes) {
        result += "\\x";
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result + "\"";
}

std::string bound_c(ScalarType type, bool minimum) {
    if (type == ScalarType::USize) return minimum ? "0" : "SIZE_MAX";
    if (minimum && !signed_integer_type(type)) return "0";
    return std::string(signed_integer_type(type) ? "INT" : "UINT") +
           std::to_string(integer_width(type)) + (minimum ? "_MIN" : "_MAX");
}

const char* runtime = R"C(
#include <stdint.h>
#include <stddef.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <math.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
_Static_assert(sizeof(size_t) == 8 && _Alignof(size_t) == 8,
               "USize requires the 64-bit target layout model");
_Static_assert(CHAR_BIT == 8 && sizeof(void *) == 8 && _Alignof(void *) == 8,
               "L001 layout model requires 8-byte pointers");
_Static_assert(sizeof(_Bool) == 1 && _Alignof(_Bool) == 1 &&
               sizeof(int8_t) == 1 && _Alignof(int8_t) == 1 &&
               sizeof(uint8_t) == 1 && _Alignof(uint8_t) == 1 &&
               sizeof(int16_t) == 2 && _Alignof(int16_t) == 2 &&
               sizeof(uint16_t) == 2 && _Alignof(uint16_t) == 2 &&
               sizeof(int32_t) == 4 && _Alignof(int32_t) == 4 &&
               sizeof(uint32_t) == 4 && _Alignof(uint32_t) == 4 &&
               sizeof(int64_t) == 8 && _Alignof(int64_t) == 8 &&
               sizeof(uint64_t) == 8 && _Alignof(uint64_t) == 8 &&
               sizeof(float) == 4 && _Alignof(float) == 4 &&
               sizeof(double) == 8 && _Alignof(double) == 8,
               "L001 scalar target layout mismatch");
#ifdef _MSC_VER
#define L001_NORETURN __declspec(noreturn)
#else
#define L001_NORETURN _Noreturn
#endif
static L001_NORETURN void l001_trap(int line) {
    fprintf(stderr, "L001 runtime trap at source line %d\n", line);
    exit(101);
}
static L001_NORETURN void l001_panic(int line, const unsigned char* message, size_t length) {
    fprintf(stderr, "L001 runtime trap at source line %d: ", line);
    fwrite(message, 1, length, stderr);
    fputc('\n', stderr);
    exit(101);
}
#define L001_CHECKED_SIGNED(T, S, MIN, MAX) \
static T l001_add_##S(T a, T b, int line) { \
    if ((b > 0 && a > (T)((MAX) - b)) || (b < 0 && a < (T)((MIN) - b))) l001_trap(line); \
    return (T)(a + b); \
} \
static T l001_sub_##S(T a, T b, int line) { \
    if ((b < 0 && a > (T)((MAX) + b)) || (b > 0 && a < (T)((MIN) + b))) l001_trap(line); \
    return (T)(a - b); \
} \
static T l001_mul_##S(T a, T b, int line) { \
    if ((a > 0 && ((b > 0 && a > (MAX) / b) || (b < 0 && b < (MIN) / a))) || \
        (a < 0 && ((b > 0 && a < (MIN) / b) || (b < 0 && a < (MAX) / b)))) l001_trap(line); \
    return (T)(a * b); \
} \
static T l001_div_##S(T a, T b, int line) { \
    if (b == 0 || (a == (MIN) && b == -1)) l001_trap(line); \
    return a / b; \
} \
static T l001_mod_##S(T a, T b, int line) { \
    if (b == 0 || (a == (MIN) && b == -1)) l001_trap(line); \
    return a % b; \
} \
static T l001_neg_##S(T a, int line) { \
    if (a == (MIN)) l001_trap(line); return (T)-a; \
} \
static void l001_shift_##S(T count, int line) { \
    if (count >= (T)(sizeof(T) * 8)) l001_trap(line); \
}
#define L001_CHECKED_UNSIGNED(T, S, MAX) \
static T l001_add_##S(T a, T b, int line) { \
    if (a > (T)((MAX) - b)) l001_trap(line); return (T)(a + b); \
} \
static T l001_sub_##S(T a, T b, int line) { \
    if (a < b) l001_trap(line); return (T)(a - b); \
} \
static T l001_mul_##S(T a, T b, int line) { \
    if (b != 0 && a > (MAX) / b) l001_trap(line); return (T)(a * b); \
} \
static T l001_div_##S(T a, T b, int line) { \
    if (b == 0) l001_trap(line); return (T)(a / b); \
} \
static T l001_mod_##S(T a, T b, int line) { \
    if (b == 0) l001_trap(line); return (T)(a % b); \
} \
static T l001_neg_##S(T a, int line) { \
    if (a != 0) l001_trap(line); return 0; \
} \
static void l001_shift_##S(T count, int line) { \
    if (count >= (T)(sizeof(T) * 8)) l001_trap(line); \
}
// Signed wrapping uses bit copies so out-of-range unsigned-to-signed casts are avoided.
#define L001_WRAP_SIGNED(T, U, S) \
static T l001_wrap_add_##S(T a, T b) { U bits = (U)((uint64_t)(U)a + (uint64_t)(U)b); T result; memcpy(&result, &bits, sizeof result); return result; } \
static T l001_wrap_sub_##S(T a, T b) { U bits = (U)((uint64_t)(U)a - (uint64_t)(U)b); T result; memcpy(&result, &bits, sizeof result); return result; } \
static T l001_wrap_mul_##S(T a, T b) { U bits = (U)((uint64_t)(U)a * (uint64_t)(U)b); T result; memcpy(&result, &bits, sizeof result); return result; }
#define L001_WRAP_UNSIGNED(T, S) \
static T l001_wrap_add_##S(T a, T b) { return (T)((uint64_t)a + (uint64_t)b); } \
static T l001_wrap_sub_##S(T a, T b) { return (T)((uint64_t)a - (uint64_t)b); } \
static T l001_wrap_mul_##S(T a, T b) { return (T)((uint64_t)a * (uint64_t)b); }
L001_CHECKED_SIGNED(int8_t, i8, INT8_MIN, INT8_MAX)
L001_CHECKED_SIGNED(int16_t, i16, INT16_MIN, INT16_MAX)
L001_CHECKED_SIGNED(int32_t, i32, INT32_MIN, INT32_MAX)
L001_CHECKED_SIGNED(int64_t, i64, INT64_MIN, INT64_MAX)
L001_CHECKED_UNSIGNED(uint8_t, u8, UINT8_MAX)
L001_CHECKED_UNSIGNED(uint16_t, u16, UINT16_MAX)
L001_CHECKED_UNSIGNED(uint32_t, u32, UINT32_MAX)
L001_CHECKED_UNSIGNED(uint64_t, u64, UINT64_MAX)
L001_CHECKED_UNSIGNED(size_t, usize, SIZE_MAX)
L001_WRAP_SIGNED(int8_t, uint8_t, i8)
L001_WRAP_SIGNED(int16_t, uint16_t, i16)
L001_WRAP_SIGNED(int32_t, uint32_t, i32)
L001_WRAP_SIGNED(int64_t, uint64_t, i64)
L001_WRAP_UNSIGNED(uint8_t, u8)
L001_WRAP_UNSIGNED(uint16_t, u16)
L001_WRAP_UNSIGNED(uint32_t, u32)
L001_WRAP_UNSIGNED(uint64_t, u64)
L001_WRAP_UNSIGNED(size_t, usize)
)C";

} // namespace

MirVerificationError::MirVerificationError(std::string error_code, std::string message, SourceOrigin at)
    : std::runtime_error(error_code + ": " + message), code(std::move(error_code)), origin(std::move(at)) {}

MirProgram lower_m0_mir(const SemanticModel& semantic, const SourceSnapshot& source) {
    MirProgram program = Lowerer(semantic, source).lower();
    program.type_layouts = compute_mir_layouts(program);
    return program;
}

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
    return std::nullopt;
}

std::vector<MirTypeLayout> compute_mir_layouts(const MirProgram& program) {
    std::map<TypeId, const HirRecordLayout*> records;
    std::map<TypeId, const HirEnumLayout*> enums;
    std::map<TypeId, const HirArrayLayout*> arrays;
    for (const auto& item : program.records) records.emplace(item.type, &item);
    for (const auto& item : program.enums) enums.emplace(item.type, &item);
    for (const auto& item : program.arrays) arrays.emplace(item.type, &item);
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
                              arrays.contains(type) ? arrays.at(type)->origin : SourceOrigin{};
        if (!records.contains(type) && !enums.contains(type) && !arrays.contains(type))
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
            TypeId element = array.element;
            if (element == text_type() || arrays.contains(element) ||
                (records.contains(element) && !records.at(element)->copy) ||
                (enums.contains(element) && !enums.at(element)->copy))
                invalid("L001-MIR-007", "Array element must be Copy", origin);
            dimensions(element);
            layout.kind = MirLayoutKind::Array;
            layout.size = 24;
            layout.alignment = 8;
            layout.fields = {{"data", 0}, {"length", 8}, {"capacity", 16}};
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
    std::vector<MirTypeLayout> result;
    for (const auto& [type, layout] : computed) { (void)type; result.push_back(layout); }
    return result;
}

void verify_mir(const MirProgram& program) {
    std::map<TypeId, const HirRecordLayout*> layouts;
    std::map<TypeId, const HirEnumLayout*> enum_layouts;
    std::map<TypeId, const HirArrayLayout*> arrays;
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
    auto valid_type = [&](TypeId type) {
        return scalar_from_id(type).has_value() || type == text_type() ||
               layouts.contains(type) || enum_layouts.contains(type) ||
               arrays.contains(type) || borrows.contains(type);
    };
    auto owned_type = [&](TypeId type) {
        if (type == text_type()) return true;
        if (arrays.contains(type)) return true;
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
        if (!valid_type(array->element) || borrows.contains(array->element) ||
            arrays.contains(array->element) || owned_type(array->element))
            invalid("L001-MIR-007", "Array element must be Copy", array->origin);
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
                    enum_layouts.contains(type) ? enum_layouts.at(type)->origin : arrays.at(type)->origin);
        if (visit_state[type] == 2) return;
        visit_state[type] = 1;
        if (arrays.contains(type)) {
            TypeId element = arrays.at(type)->element;
            if (layouts.contains(element) || enum_layouts.contains(element)) visit(element);
        } else if (layouts.contains(type)) {
            for (const auto& field : layouts.at(type)->fields)
                if (layouts.contains(field.type) || enum_layouts.contains(field.type) ||
                    arrays.contains(field.type)) visit(field.type);
        } else {
            for (const auto& variant : enum_layouts.at(type)->variants)
                for (TypeId payload : variant.payload)
                    if (layouts.contains(payload) || enum_layouts.contains(payload) ||
                        arrays.contains(payload)) visit(payload);
        }
        visit_state[type] = 2;
    };
    for (const auto& [type, ignored] : layouts) { (void)ignored; visit(type); }
    for (const auto& [type, ignored] : enum_layouts) { (void)ignored; visit(type); }
    for (const auto& [type, ignored] : arrays) { (void)ignored; visit(type); }
    std::map<SymbolId, const MirFunction*> signatures;
    for (const auto& function : program.functions) {
        verify_origin(program, function.origin);
        if (!valid_type(function.result_type) || borrows.contains(function.result_type))
            invalid("L001-MIR-007", "unsupported function result type", function.origin);
        if (function.symbol.value == 0 || !signatures.emplace(function.symbol, &function).second)
            invalid("L001-MIR-001", "duplicate or missing function symbol", function.origin);
        if (function.external) {
            auto ffi_type = [&](TypeId type, bool result) {
                if (auto scalar = scalar_from_id(type)) return result || *scalar != ScalarType::Unit;
                auto record = layouts.find(type);
                if (record == layouts.end() || !record->second->copy || record->second->fields.empty())
                    return false;
                for (const auto& field : record->second->fields) {
                    auto scalar = scalar_from_id(field.type);
                    if (!scalar || *scalar == ScalarType::Unit) return false;
                }
                return true;
            };
            if (!ffi_type(function.result_type, true) || !function.owners.empty() ||
                !function.blocks.empty() || function.entry.value != 0)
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
                    size_t arity = op.arithmetic_op == "clone" || op.arithmetic_op == "byte_len" ? 1 :
                                   op.arithmetic_op == "from_utf8" ? 1 :
                                   op.arithmetic_op == "equals" || op.arithmetic_op == "concat" ? 2 : 0;
                    TypeId result_type = op.arithmetic_op == "from_utf8" ?
                                         SemanticModel::intern_type("Result<Text,Utf8Error>") :
                                         op.arithmetic_op == "byte_len" ? scalar_id(ScalarType::USize) :
                                         op.arithmetic_op == "equals" ? bool_type() : text_type();
                    TypeId base = op.arithmetic_op == "from_utf8" ?
                                  SemanticModel::intern_type("Array<U8>") : text_type();
                    TypeId borrow = op.arithmetic_op == "from_utf8" ?
                                    SemanticModel::intern_type("&Array<U8>") :
                                    SemanticModel::intern_type("&Text");
                    if (!arity || op.inputs.size() != arity || op.type != result_type ||
                        !borrows.contains(borrow) || borrows.at(borrow).base != base ||
                        (op.arithmetic_op == "from_utf8" &&
                         (!arrays.contains(base) || !enum_layouts.contains(result_type))))
                        invalid("L001-MIR-007", "invalid Text operation", op.origin);
                    for (ValueId input : op.inputs)
                        if (available.at(input) != borrow)
                            invalid("L001-MIR-007", "Text operation requires matching shared borrow", op.origin);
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
                case MirOpKind::Fs: {
                    bool read_bytes = op.arithmetic_op == "read_bytes";
                    bool read_text = op.arithmetic_op == "read_text";
                    bool write_bytes = op.arithmetic_op == "write_bytes";
                    bool write_text = op.arithmetic_op == "write_text";
                    if (!read_bytes && !read_text && !write_bytes && !write_text)
                        invalid("L001-MIR-007", "invalid filesystem operation", op.origin);
                    TypeId result = SemanticModel::intern_type(read_bytes ? "Result<Array<U8>,IoError>" :
                        read_text ? "Result<Text,IoError>" : "Result<Unit,IoError>");
                    size_t arity = read_bytes || read_text ? 1U : 2U;
                    TypeId path = SemanticModel::intern_type("&Text");
                    TypeId bytes = SemanticModel::intern_type("&Array<U8>");
                    if (op.type != result || !enum_layouts.contains(result) ||
                        op.inputs.size() != arity || available.at(op.inputs[0]) != path ||
                        (arity == 2 && available.at(op.inputs[1]) !=
                         (write_bytes ? bytes : path)) ||
                        (read_bytes && !arrays.contains(SemanticModel::intern_type("Array<U8>"))))
                        invalid("L001-MIR-007", "filesystem operation type mismatch", op.origin);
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
                        arrays.at(borrow->second.base)->element != op.type)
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
                                 op.arithmetic_op == "pop" || op.arithmetic_op == "sort";
                    size_t arity = op.arithmetic_op == "push" || op.arithmetic_op == "reserve" ? 2U : 1U;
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
                    if (op.type != result ||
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

MirCEmission emit_mir_c_sections(const MirProgram& program, const SourceSnapshot& source,
                                  bool external_linkage, std::function<int(Span)> source_line) {
    verify_mir(program);
    if (source.bytes().size() != program.source_bytes ||
        SemanticModel::fingerprint(source) != program.document_hash)
        throw std::logic_error("MIR and source snapshot differ");
    std::map<SymbolId, const MirFunction*> names;
    for (const auto& function : program.functions) names.emplace(function.symbol, &function);
    std::ostringstream out;
    out << "/* Generated by L001, a RavenFrostStudios project. */\n"
        << "/* Generated by l001c MIR; target-specific private layout model: "
        << program.target_layout_model << ". Not a stable public ABI. */\n"
        << runtime << "\n";
    out << R"C(
#include <errno.h>
typedef struct l001_text_owner {
    size_t refs;
    size_t length;
    unsigned char bytes[];
} l001_text_owner;
typedef struct { const unsigned char *data; size_t length; l001_text_owner *owner; } l001_text;
_Static_assert(sizeof(l001_text) == 24 && _Alignof(l001_text) == 8 &&
               offsetof(l001_text, data) == 0 &&
               offsetof(l001_text, length) == 8 &&
               offsetof(l001_text, owner) == 16,
               "L001 Text target layout mismatch");
#ifndef L001_TEST_TEXT_REFCOUNT_MAX
#define L001_TEST_TEXT_REFCOUNT_MAX SIZE_MAX
#endif
static L001_NORETURN void l001_text_resource_trap(int line, const char *reason) {
    fprintf(stderr, "L001 Text %s at source line %d\n", reason, line);
    exit(102);
}
static int l001_valid_utf8(const unsigned char *bytes, size_t length) {
    for (size_t i = 0; i < length;) {
        unsigned char a = bytes[i];
        if (a < 0x80) { ++i; continue; }
        size_t width = a >= 0xc2 && a <= 0xdf ? 2 :
                       a >= 0xe0 && a <= 0xef ? 3 :
                       a >= 0xf0 && a <= 0xf4 ? 4 : 0;
        if (!width || width > length - i) return 0;
        for (size_t j = 1; j < width; ++j)
            if ((bytes[i + j] & 0xc0) != 0x80) return 0;
        unsigned char b = bytes[i + 1];
        if ((a == 0xe0 && b < 0xa0) || (a == 0xed && b > 0x9f) ||
            (a == 0xf0 && b < 0x90) || (a == 0xf4 && b > 0x8f)) return 0;
        i += width;
    }
    return 1;
}
static l001_text l001_text_allocate(size_t length, int line) {
    if (length > SIZE_MAX - sizeof(l001_text_owner))
        l001_text_resource_trap(line, "allocation overflow");
#ifdef L001_TEST_TEXT_FAIL_ALLOC
    l001_text_resource_trap(line, "out of memory");
#endif
    l001_text_owner *owner = (l001_text_owner *)malloc(sizeof(l001_text_owner) + length);
    if (!owner) l001_text_resource_trap(line, "out of memory");
    owner->refs = 1;
    owner->length = length;
#ifdef L001_TEST_TEXT_ALLOC_TRACE
    fprintf(stderr, "alloc:%zu\n", length);
#endif
    return (l001_text){owner->bytes, length, owner};
}
static l001_text l001_text_from_utf8(const unsigned char *bytes, size_t length, int line) {
    if (!bytes && length) l001_trap(line);
    if (!l001_valid_utf8(bytes, length)) l001_trap(line);
    l001_text result = l001_text_allocate(length, line);
    if (length) memcpy(result.owner->bytes, bytes, length);
    return result;
}
static int l001_text_try_copy_valid(const unsigned char *bytes, size_t length,
                                    l001_text *output) {
    if (length > SIZE_MAX - sizeof(l001_text_owner)) return EOVERFLOW;
#ifdef L001_TEST_TEXT_FAIL_ALLOC
    return ENOMEM;
#endif
    l001_text_owner *owner = (l001_text_owner *)malloc(sizeof(l001_text_owner) + length);
    if (!owner) return ENOMEM;
    owner->refs = 1;
    owner->length = length;
    if (length) memcpy(owner->bytes, bytes, length);
#ifdef L001_TEST_TEXT_ALLOC_TRACE
    fprintf(stderr, "alloc:%zu\n", length);
#endif
    *output = (l001_text){owner->bytes, length, owner};
    return 0;
}
static l001_text l001_text_clone(const l001_text *source, int line) {
    if (source->owner) {
        if (!source->owner->refs) l001_text_resource_trap(line, "refcount underflow");
        if (source->owner->refs >= L001_TEST_TEXT_REFCOUNT_MAX)
            l001_text_resource_trap(line, "refcount overflow");
        ++source->owner->refs;
    }
    return *source;
}
static uint64_t l001_text_byte_len(const l001_text *source) {
    return (uint64_t)source->length;
}
static uint8_t l001_text_equals(const l001_text *left, const l001_text *right) {
    return left->length == right->length &&
           (left->data == right->data || !memcmp(left->data, right->data, left->length));
}
static l001_text l001_text_concat(const l001_text *left, const l001_text *right, int line) {
    if (right->length > SIZE_MAX - left->length)
        l001_text_resource_trap(line, "allocation overflow");
    l001_text result = l001_text_allocate(left->length + right->length, line);
    if (left->length) memcpy(result.owner->bytes, left->data, left->length);
    if (right->length) memcpy(result.owner->bytes + left->length, right->data, right->length);
    return result;
}
extern int l001_process_argc;
extern char **l001_process_argv;
static L001_NORETURN void l001_console_write_failure(int line) {
    fprintf(stderr, "L001 console write failure at source line %d\n", line);
    exit(102);
}
static void l001_console_print_i64(FILE *stream, int64_t value, int line) {
    if (fprintf(stream, "%" PRId64 "\n", value) < 0 || fflush(stream) == EOF)
        l001_console_write_failure(line);
}
static void l001_console_print_usize(FILE *stream, size_t value, int line) {
    if (fprintf(stream, "%zu\n", value) < 0 || fflush(stream) == EOF)
        l001_console_write_failure(line);
}
static void l001_console_print_text(FILE *stream, const l001_text *value, int line) {
    if ((value->length && fwrite(value->data, 1, value->length, stream) != value->length) ||
        fputc('\n', stream) == EOF || fflush(stream) == EOF)
        l001_console_write_failure(line);
}
typedef struct { unsigned char *data; size_t length; size_t capacity; } l001_fs_buffer;
static int l001_fs_path(const l001_text *path, char **output) {
    if (path->length && memchr(path->data, 0, path->length)) return EINVAL;
    if (path->length == SIZE_MAX) return ENAMETOOLONG;
    char *copy = (char *)malloc(path->length + 1);
    if (!copy) return ENOMEM;
    if (path->length) memcpy(copy, path->data, path->length);
    copy[path->length] = 0;
    *output = copy;
    return 0;
}
static int l001_fs_read(const l001_text *path, l001_fs_buffer *output) {
    char *name = NULL;
    int error = l001_fs_path(path, &name);
    if (error) return error;
    FILE *file = fopen(name, "rb");
    error = file ? 0 : (errno ? errno : EIO);
    free(name);
    if (error) return error;
    *output = (l001_fs_buffer){NULL, 0, 0};
    unsigned char chunk[4096];
    for (;;) {
        size_t count = fread(chunk, 1, sizeof(chunk), file);
        if (count) {
            if (count > SIZE_MAX - output->length) { error = EOVERFLOW; break; }
            size_t required = output->length + count;
            if (required > output->capacity) {
                size_t next = output->capacity ? output->capacity : sizeof(chunk);
                while (next < required) {
                    if (next > SIZE_MAX / 2) { next = required; break; }
                    next *= 2;
                }
                unsigned char *grown = (unsigned char *)realloc(output->data, next);
                if (!grown) { error = ENOMEM; break; }
                output->data = grown;
                output->capacity = next;
            }
            memcpy(output->data + output->length, chunk, count);
            output->length = required;
        }
        if (count < sizeof(chunk)) {
            if (ferror(file)) error = errno ? errno : EIO;
            break;
        }
    }
    if (fclose(file) != 0 && !error) error = errno ? errno : EIO;
    if (error) {
        free(output->data);
        *output = (l001_fs_buffer){NULL, 0, 0};
    }
    return error;
}
static int l001_fs_write(const l001_text *path, const unsigned char *bytes, size_t length) {
    char *name = NULL;
    int error = l001_fs_path(path, &name);
    if (error) return error;
    FILE *file = fopen(name, "wb");
    error = file ? 0 : (errno ? errno : EIO);
    free(name);
    if (error) return error;
    if (length && fwrite(bytes, 1, length, file) != length)
        error = errno ? errno : EIO;
    if (fflush(file) != 0 && !error) error = errno ? errno : EIO;
    if (fclose(file) != 0 && !error) error = errno ? errno : EIO;
    return error;
}
static int l001_num_parse_decimal(const l001_text *source, uint64_t maximum,
                                  int signed_target, uint64_t *magnitude, int *negative) {
    if (!source || !source->length) return 1;
    size_t index = 0;
    *negative = source->data[0] == '-';
    if (*negative || source->data[0] == '+') ++index;
    if (index == source->length) return 1;
    uint64_t limit = maximum + (signed_target && *negative ? UINT64_C(1) : UINT64_C(0));
    uint64_t value = 0;
    int malformed = 0, overflow = 0;
    for (; index < source->length; ++index) {
        unsigned char byte = source->data[index];
        if (byte < '0' || byte > '9') { malformed = 1; continue; }
        unsigned digit = (unsigned)(byte - '0');
        if (!overflow) {
            if (value > limit / 10 ||
                (value == limit / 10 && digit > limit % 10)) overflow = 1;
            else value = value * 10 + digit;
        }
    }
    if (malformed) return 1;
    if (overflow || (*negative && !signed_target)) return 2;
    *magnitude = value;
    return 0;
}
static l001_text l001_num_format_i64(int64_t value, int line) {
    char buffer[64];
    int length = snprintf(buffer, sizeof(buffer), "%" PRId64, value);
    if (length < 0 || (size_t)length >= sizeof(buffer)) l001_text_resource_trap(line, "format failure");
    return l001_text_from_utf8((const unsigned char *)buffer, (size_t)length, line);
}
static l001_text l001_num_format_u64(uint64_t value, int line) {
    char buffer[64];
    int length = snprintf(buffer, sizeof(buffer), "%" PRIu64, value);
    if (length < 0 || (size_t)length >= sizeof(buffer)) l001_text_resource_trap(line, "format failure");
    return l001_text_from_utf8((const unsigned char *)buffer, (size_t)length, line);
}
static l001_text l001_num_format_f32(float value, int line) {
    char buffer[64];
    int length = snprintf(buffer, sizeof(buffer), "%.9g", (double)value);
    if (length < 0 || (size_t)length >= sizeof(buffer)) l001_text_resource_trap(line, "format failure");
    return l001_text_from_utf8((const unsigned char *)buffer, (size_t)length, line);
}
static l001_text l001_num_format_f64(double value, int line) {
    char buffer[64];
    int length = snprintf(buffer, sizeof(buffer), "%.17g", value);
    if (length < 0 || (size_t)length >= sizeof(buffer)) l001_text_resource_trap(line, "format failure");
    return l001_text_from_utf8((const unsigned char *)buffer, (size_t)length, line);
}
static void l001_text_release(l001_text value) {
    if (!value.owner) return;
    if (!value.owner->refs) l001_text_resource_trap(0, "refcount underflow");
    if (--value.owner->refs == 0) {
#ifdef L001_TEST_TEXT_ALLOC_TRACE
        fprintf(stderr, "free:%zu\n", value.owner->length);
#endif
        free(value.owner);
    }
}
static L001_NORETURN void l001_array_resource_trap(int line, const char *reason) {
    fprintf(stderr, "L001 Array %s at source line %d\n", reason, line);
    exit(102);
}
static void *l001_array_grow(void *data, size_t length, size_t *capacity,
                             size_t additional, size_t element_size, int line) {
    if (!element_size || additional > SIZE_MAX - length)
        l001_array_resource_trap(line, "capacity overflow");
    size_t required = length + additional;
    size_t maximum = SIZE_MAX / element_size;
    if (required > maximum) l001_array_resource_trap(line, "capacity overflow");
    if (required <= *capacity) return data;
    size_t next = *capacity ? *capacity : 4;
    if (next > maximum) next = maximum;
    while (next < required) {
        if (next > maximum / 2) { next = maximum; break; }
        next *= 2;
    }
    if (next < required) l001_array_resource_trap(line, "capacity overflow");
#ifdef L001_TEST_ARRAY_FAIL_ALLOC
    l001_array_resource_trap(line, "out of memory");
#endif
    void *grown = realloc(data, next * element_size);
    if (!grown) l001_array_resource_trap(line, "out of memory");
#ifdef L001_TEST_ARRAY_ALLOC_TRACE
    fprintf(stderr, "array_alloc:%zu\n", next);
#endif
    *capacity = next;
    return grown;
}
)C";
    std::map<TypeId, const HirRecordLayout*> layouts;
    std::map<TypeId, const HirEnumLayout*> enum_layouts;
    std::map<TypeId, const HirArrayLayout*> arrays;
    for (const auto& record : program.records) layouts.emplace(record.type, &record);
    for (const auto& enumeration : program.enums) enum_layouts.emplace(enumeration.type, &enumeration);
    for (const auto& array : program.arrays) arrays.emplace(array.type, &array);
    std::set<TypeId> emitted_types;
    std::function<void(TypeId)> emit_type = [&](TypeId type) {
        if (emitted_types.contains(type)) return;
        if (arrays.contains(type)) {
            TypeId element = arrays.at(type)->element;
            if (layouts.contains(element) || enum_layouts.contains(element) || arrays.contains(element))
                emit_type(element);
            out << "typedef struct { " << c_type(element, program)
                << " *data; size_t length; size_t capacity; } " << c_type(type, program) << ";\n";
        } else if (layouts.contains(type)) {
            const auto& record = *layouts.at(type);
            for (const auto& field : record.fields)
                if (layouts.contains(field.type) || enum_layouts.contains(field.type) ||
                    arrays.contains(field.type)) emit_type(field.type);
            out << "typedef struct {\n";
            if (record.fields.empty()) out << "    uint8_t l001_empty;\n";
            for (const auto& field : record.fields)
                out << "    " << c_type(field.type, program) << " " << field_name(field.name) << ";\n";
            out << "} " << c_type(type, program) << ";\n";
        } else {
            const auto& enumeration = *enum_layouts.at(type);
            for (const auto& variant : enumeration.variants)
                for (TypeId payload : variant.payload)
                    if (layouts.contains(payload) || enum_layouts.contains(payload) ||
                        arrays.contains(payload)) emit_type(payload);
            out << "typedef struct {\n    uint32_t l001_tag;\n    union {\n";
            for (const auto& variant : enumeration.variants) {
                out << "        struct {\n";
                if (variant.payload.empty()) out << "            uint8_t l001_empty;\n";
                for (size_t i = 0; i < variant.payload.size(); ++i)
                    out << "            " << c_type(variant.payload[i], program) << " l001_slot_" << i << ";\n";
                out << "        } l001_variant_" << variant.name << ";\n";
            }
            out << "    } l001_payload;\n} " << c_type(type, program) << ";\n";
        }
        emitted_types.insert(type);
    };
    for (const auto& record : program.records) emit_type(record.type);
    for (const auto& enumeration : program.enums) emit_type(enumeration.type);
    for (const auto& array : program.arrays) emit_type(array.type);
    for (const auto& layout : program.type_layouts) {
        std::string name = c_type(layout.type, program);
        out << "_Static_assert(sizeof(" << name << ") == " << layout.size
            << " && _Alignof(" << name << ") == " << layout.alignment
            << ", \"L001 target aggregate layout mismatch\");\n";
        if (layout.kind == MirLayoutKind::Record) {
            for (const auto& field : layout.fields)
                out << "_Static_assert(offsetof(" << name << ", " << field_name(field.name)
                    << ") == " << field.offset << ", \"L001 record field offset mismatch\");\n";
        } else if (layout.kind == MirLayoutKind::Array) {
            for (const auto& field : layout.fields)
                out << "_Static_assert(offsetof(" << name << ", " << field.name
                    << ") == " << field.offset << ", \"L001 Array field offset mismatch\");\n";
        } else {
            out << "_Static_assert(offsetof(" << name << ", l001_tag) == "
                << layout.tag_offset << " && offsetof(" << name << ", l001_payload) == "
                << layout.payload_offset << ", \"L001 enum tag/payload offset mismatch\");\n";
            for (const auto& variant : layout.variants) {
                out << "_Static_assert(sizeof(((" << name << " *)0)->l001_payload.l001_variant_"
                    << variant.name << ") == " << variant.size
                    << ", \"L001 enum variant size mismatch\");\n";
                for (size_t slot = 0; slot < variant.payload_offsets.size(); ++slot)
                    out << "_Static_assert(offsetof(" << name << ", l001_payload.l001_variant_"
                        << variant.name << ".l001_slot_" << slot << ") == "
                        << layout.payload_offset + variant.payload_offsets[slot]
                        << ", \"L001 enum payload offset mismatch\");\n";
            }
        }
    }
    for (const auto& array : program.arrays) {
        std::string name = c_type(array.type, program);
        std::string element = c_type(array.element, program);
        out << "static " << name << " " << name << "_new(size_t length, int line) {\n"
               "    " << name << " result = {NULL, 0, 0};\n"
               "    result.data = (" << element << " *)l001_array_grow(NULL, 0, &result.capacity, length, sizeof(" << element << "), line);\n"
               "    result.length = length;\n"
               "    return result;\n}\n";
        out << "static " << name << " " << name << "_clone(const " << name << " *source, int line) {\n"
               "    " << name << " result = " << name << "_new(source->length, line);\n"
               "    if (source->length) memcpy(result.data, source->data, source->length * sizeof(" << element << "));\n"
               "    return result;\n}\n";
        out << "static " << element << " " << name << "_get(const " << name << " *source, size_t index, int line) {\n"
               "    if (index >= source->length) l001_trap(line);\n"
               "    return source->data[index];\n}\n";
        out << "static void " << name << "_set(" << name << " *source, size_t index, "
            << element << " value, int line) {\n"
               "    if (index >= source->length) l001_trap(line);\n"
               "    source->data[index] = value;\n}\n";
        out << "static void " << name << "_reserve(" << name << " *source, size_t additional, int line) {\n"
               "    source->data = (" << element << " *)l001_array_grow(source->data, source->length, &source->capacity, additional, sizeof(" << element << "), line);\n"
               "}\n";
        out << "static void " << name << "_push(" << name << " *source, " << element << " value, int line) {\n"
               "    " << name << "_reserve(source, 1, line);\n"
               "    source->data[source->length++] = value;\n}\n";
        std::string option = c_type(SemanticModel::intern_type("Option<" + array.name.substr(6)), program);
        out << "static " << option << " " << name << "_pop(" << name << " *source) {\n"
               "    " << option << " result = {0};\n"
               "    if (source->length == 0) { result.l001_tag = 1U; return result; }\n"
               "    result.l001_tag = 0U;\n"
               "    result.l001_payload.l001_variant_Some.l001_slot_0 = source->data[--source->length];\n"
               "    return result;\n}\n";
        if (array.element == scalar_id(ScalarType::I64) ||
            array.element == scalar_id(ScalarType::U64)) {
            out << "static void " << name << "_sift(" << element
                << " *data, size_t root, size_t count) {\n"
                   "    while (count >= 2 && root <= (count - 2) / 2) {\n"
                   "        size_t child = root * 2 + 1;\n"
                   "        if (child + 1 < count && data[child] < data[child + 1]) ++child;\n"
                   "        if (data[root] >= data[child]) break;\n"
                   "        " << element << " swap = data[root];\n"
                   "        data[root] = data[child]; data[child] = swap;\n"
                   "        root = child;\n"
                   "    }\n}\n";
            out << "static void " << name << "_sort(" << name << " *source) {\n"
                   "    size_t count = source->length;\n"
                   "    if (count < 2) return;\n"
                   "    for (size_t start = count / 2; start > 0; ) {\n"
                   "        --start; " << name << "_sift(source->data, start, count);\n"
                   "    }\n"
                   "    for (size_t end = count; end > 1; ) {\n"
                   "        --end;\n"
                   "        " << element << " swap = source->data[0];\n"
                   "        source->data[0] = source->data[end]; source->data[end] = swap;\n"
                   "        " << name << "_sift(source->data, 0, end);\n"
                   "    }\n}\n";
        }
    }
    out << "static void " << drop_name(text_type()) << "(l001_text value) {\n"
           "#ifdef L001_TEST_DROP_TRACE\n"
           "    fputs(\"drop:\", stderr);\n"
           "    fwrite(value.data, 1, value.length, stderr);\n"
           "    fputc('\\n', stderr);\n"
           "#endif\n"
           "    l001_text_release(value);\n"
           "}\n";
    std::set<TypeId> emitted_drops{text_type()};
    std::function<void(TypeId)> emit_drop = [&](TypeId type) {
        if (emitted_drops.contains(type)) return;
        if (arrays.contains(type)) {
            out << "static void " << drop_name(type) << "(" << c_type(type, program) << " value) {\n"
                   "#ifdef L001_TEST_ARRAY_ALLOC_TRACE\n"
                   "    if (value.data) fprintf(stderr, \"array_free:%zu\\n\", value.capacity);\n"
                   "#endif\n"
                   "    free(value.data);\n}\n";
            emitted_drops.insert(type);
            return;
        }
        if (enum_layouts.contains(type)) {
            const auto& enumeration = *enum_layouts.at(type);
            for (const auto& variant : enumeration.variants)
                for (TypeId payload : variant.payload)
                    if (payload == text_type() || arrays.contains(payload) ||
                        (layouts.contains(payload) && !layouts.at(payload)->copy) ||
                        (enum_layouts.contains(payload) && !enum_layouts.at(payload)->copy))
                        emit_drop(payload);
            out << "static void " << drop_name(type) << "(" << c_type(type, program)
                << " value) {\n    switch (value.l001_tag) {\n";
            for (size_t tag = 0; tag < enumeration.variants.size(); ++tag) {
                const auto& variant = enumeration.variants[tag];
                out << "    case " << tag << "U:\n";
                for (size_t slot = variant.payload.size(); slot > 0; --slot) {
                    TypeId payload = variant.payload[slot - 1];
                    if (payload == text_type() || arrays.contains(payload) ||
                        (layouts.contains(payload) && !layouts.at(payload)->copy) ||
                        (enum_layouts.contains(payload) && !enum_layouts.at(payload)->copy))
                        out << "        " << drop_name(payload) << "(value.l001_payload.l001_variant_"
                            << variant.name << ".l001_slot_" << slot - 1 << ");\n";
                }
                out << "        break;\n";
            }
            out << "    default: l001_trap(0);\n    }\n}\n";
            emitted_drops.insert(type);
            return;
        }
        auto found = layouts.find(type);
        if (found == layouts.end()) throw std::logic_error("owned destructor type is unsupported");
        const auto& record = *found->second;
        for (const auto& field : record.fields)
            if (field.type == text_type() || arrays.contains(field.type) ||
                (layouts.contains(field.type) && !layouts.at(field.type)->copy) ||
                (enum_layouts.contains(field.type) && !enum_layouts.at(field.type)->copy)) emit_drop(field.type);
        out << "static void " << drop_name(type) << "(" << c_type(type, program) << " value) {\n";
        for (auto it = record.fields.rbegin(); it != record.fields.rend(); ++it)
            if (it->type == text_type() || arrays.contains(it->type) ||
                (layouts.contains(it->type) && !layouts.at(it->type)->copy) ||
                (enum_layouts.contains(it->type) && !enum_layouts.at(it->type)->copy))
                out << "    " << drop_name(it->type) << "(value." << field_name(it->name) << ");\n";
        out << "}\n";
        emitted_drops.insert(type);
    };
    for (const auto& record : program.records) if (!record.copy) emit_drop(record.type);
    for (const auto& enumeration : program.enums) if (!enumeration.copy) emit_drop(enumeration.type);
    for (const auto& array : program.arrays) emit_drop(array.type);
    MirCEmission sections;
    sections.runtime_header = out.str();
    auto signature = [&](std::ostream& stream, const MirFunction& function) {
        if (!external_linkage && !function.external) stream << "static ";
        if (function.external && function.result_type == scalar_id(ScalarType::Unit)) stream << "void";
        else stream << c_type(function.result_type, program);
        stream << " " << (function.external ? function.name : function_name(function.name)) << "(";
        if (function.parameters.empty()) stream << "void";
        for (size_t i = 0; i < function.parameters.size(); ++i) {
            if (i) stream << ", ";
            stream << c_type(function.parameters[i].type, program) << " " << parameter_name(function.parameters[i].name);
        }
        stream << ")";
    };
    out.str({});
    out.clear();
    for (const auto& function : program.functions) { signature(out, function); out << ";\n"; }
    sections.prototypes = out.str();
    for (const auto& function : program.functions) {
        if (function.external) continue;
        std::ostringstream body;
        std::ostream& out = body;
        signature(out, function); out << " {\n";
        std::map<ValueId, TypeId> values;
        for (const auto& block : function.blocks) {
            for (const auto& parameter : block.parameters) values.emplace(parameter.value, parameter.type);
            for (const auto& op : block.operations)
                if (op.result.value) values.emplace(op.result, op.type);
        }
        for (const auto& [id, type] : values)
            out << "    " << c_type(type, program) << " " << value_name(id) << ";\n";
        std::map<SymbolId, TypeId> owner_types;
        for (const auto& owner : function.owners) {
            owner_types.emplace(owner.symbol, owner.type);
            out << "    uint8_t " << live_name(owner.symbol) << " = "
                << (owner.parameter ? "1" : "0") << ";\n";
        }
        out << "    goto " << block_name(function.entry) << ";\n";
        auto edge_assignments = [&](BlockId target, const std::vector<ValueId>& arguments) {
            const MirBlock* destination = nullptr;
            for (const auto& candidate : function.blocks)
                if (candidate.id == target) { destination = &candidate; break; }
            out << "        {\n";
            for (size_t i = 0; i < arguments.size(); ++i)
                out << "            " << c_type(destination->parameters[i].type, program) << " l001_edge_arg_" << i
                    << " = " << value_name(arguments[i]) << ";\n";
            for (size_t i = 0; i < arguments.size(); ++i)
                out << "            " << value_name(destination->parameters[i].value) << " = l001_edge_arg_"
                    << i << ";\n";
            out << "            goto " << block_name(target) << ";\n";
            out << "        }\n";
        };
        for (const auto& block : function.blocks) {
            out << block_name(block.id) << ":\n";
            for (const auto& op : block.operations) {
                int line = source_line ? source_line(op.origin.span) :
                    static_cast<int>(source.line_column(op.origin.span.start).line);
                std::string result = value_name(op.result);
                if (op.kind == MirOpKind::Constant) {
                    if (op.type == text_type())
                        out << "    " << result << " = (l001_text){(const unsigned char*)"
                            << bytes_c(op.text_bytes) << ", " << op.text_bytes.size() << ", NULL};\n";
                    else out << "    " << result << " = " << constant_c(op) << ";\n";
                } else if (op.kind == MirOpKind::ParameterLoad) {
                    out << "    " << result << " = " << parameter_name(function.parameters[op.parameter_index].name) << ";\n";
                } else if (op.kind == MirOpKind::Copy || op.kind == MirOpKind::Move) {
                    out << "    " << result << " = " << value_name(op.inputs[0]) << ";\n";
                    if (op.kind == MirOpKind::Move && op.owner.value)
                        out << "    " << live_name(op.owner) << " = 0;\n";
                } else if (op.kind == MirOpKind::Own) {
                    out << "    " << live_name(op.owner) << " = 1;\n";
                    out << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::Drop) {
                    out << "    if (" << live_name(op.owner) << ") {\n"
                        << "        " << drop_name(owner_types.at(op.owner)) << "("
                        << value_name(op.inputs[0]) << ");\n"
                        << "        " << live_name(op.owner) << " = 0;\n"
                        << "    }\n";
                    out << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::DropValue) {
                    out << "    " << drop_name(values.at(op.inputs[0])) << "("
                        << value_name(op.inputs[0]) << ");\n";
                    out << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::Borrow) {
                    bool from_pointer = false;
                    for (const auto& borrow : program.borrow_types)
                        if (borrow.type == values.at(op.inputs[0])) from_pointer = true;
                    out << "    " << result << " = " << (from_pointer ? "" : "&")
                        << value_name(op.inputs[0]) << ";\n";
                } else if (op.kind == MirOpKind::Deref) {
                    out << "    " << result << " = *" << value_name(op.inputs[0]) << ";\n";
                } else if (op.kind == MirOpKind::StoreRef) {
                    out << "    *" << value_name(op.inputs[0]) << " = " << value_name(op.inputs[1]) << ";\n";
                    out << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::FieldBorrow) {
                    out << "    " << result << " = &" << value_name(op.inputs[0]) << "->"
                        << field_name(op.field_name) << ";\n";
                } else if (op.kind == MirOpKind::RecordConstruct) {
                    if (op.inputs.empty()) out << "    " << result << ".l001_empty = 0;\n";
                    for (size_t i = 0; i < op.inputs.size(); ++i)
                        out << "    " << result << "." << field_name(op.field_names[i]) << " = "
                            << value_name(op.inputs[i]) << ";\n";
                } else if (op.kind == MirOpKind::RecordField) {
                    out << "    " << result << " = " << value_name(op.inputs[0]) << "."
                        << field_name(op.field_name) << ";\n";
                } else if (op.kind == MirOpKind::EnumConstruct) {
                    const auto& variants = enum_layouts.at(op.type)->variants;
                    size_t tag = 0;
                    while (variants[tag].name != op.field_name) ++tag;
                    out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n";
                    out << "    " << result << ".l001_tag = " << tag << "U;\n";
                    for (size_t i = 0; i < op.inputs.size(); ++i)
                        out << "    " << result << ".l001_payload.l001_variant_" << op.field_name
                            << ".l001_slot_" << i << " = " << value_name(op.inputs[i]) << ";\n";
                } else if (op.kind == MirOpKind::EnumTag) {
                    out << "    if (" << value_name(op.inputs[0]) << ".l001_tag >= "
                        << enum_layouts.at(values.at(op.inputs[0]))->variants.size()
                        << "U) l001_trap(" << line << ");\n";
                    out << "    " << result << " = " << value_name(op.inputs[0]) << ".l001_tag;\n";
                } else if (op.kind == MirOpKind::EnumPayload) {
                    const auto& variants = enum_layouts.at(values.at(op.inputs[0]))->variants;
                    size_t tag = 0;
                    while (variants[tag].name != op.field_name) ++tag;
                    out << "    if (" << value_name(op.inputs[0]) << ".l001_tag != " << tag
                        << "U) l001_trap(" << line << ");\n";
                    out << "    " << result << " = " << value_name(op.inputs[0])
                        << ".l001_payload.l001_variant_" << op.field_name
                        << ".l001_slot_" << op.parameter_index << ";\n";
                } else if (op.kind == MirOpKind::Check) {
                    if (op.arithmetic_op == "convert") {
                        auto source_type = *scalar_from_id(values.at(op.inputs[0]));
                        auto target_type = *scalar_from_id(op.type);
                        std::string value = value_name(op.inputs[0]);
                        std::string upper = bound_c(target_type, false);
                        std::string condition;
                        if (floating_type(source_type)) {
                            unsigned width = integer_width(target_type);
                            unsigned exponent = signed_integer_type(target_type) ? width - 1 : width;
                            std::string high = "0x1p" + std::to_string(exponent) + "L";
                            std::string low = signed_integer_type(target_type) ? "-" + high : "0.0L";
                            condition = "!isfinite(" + value + ") || (long double)" + value +
                                        " < " + low + " || (long double)" + value + " >= " + high;
                        } else if (signed_integer_type(source_type)) {
                            if (signed_integer_type(target_type))
                                condition = "(int64_t)" + value + " < (int64_t)" + bound_c(target_type, true) +
                                            " || (int64_t)" + value + " > (int64_t)" + upper;
                            else condition = value + " < 0 || (uint64_t)" + value + " > (uint64_t)" + upper;
                        } else condition = "(uint64_t)" + value + " > (uint64_t)" + upper;
                        out << "    if (" << condition << ") l001_trap(" << line << ");\n";
                    } else if (op.arithmetic_op == "<<" || op.arithmetic_op == ">>") {
                        out << "    l001_shift_" << suffix(op.type) << "(" << value_name(op.inputs[1])
                            << ", " << line << ");\n";
                    } else {
                        std::string helper = op.inputs.size() == 1 ? "neg" : std::string(binary_helper(op.arithmetic_op));
                        out << "    (void)l001_" << helper << "_" << suffix(op.type) << "(";
                        for (ValueId input : op.inputs) out << value_name(input) << ", ";
                        out << line << ");\n";
                    }
                } else if (op.kind == MirOpKind::Unary) {
                    out << "    " << result << " = " << op.arithmetic_op << value_name(op.inputs[0]) << ";\n";
                } else if (op.kind == MirOpKind::Binary) {
                    out << "    " << result << " = " << value_name(op.inputs[0]) << " " << op.arithmetic_op
                        << " " << value_name(op.inputs[1]) << ";\n";
                } else if (op.kind == MirOpKind::Compare) {
                    out << "    " << result << " = " << value_name(op.inputs[0]) << " " << op.arithmetic_op
                        << " " << value_name(op.inputs[1]) << ";\n";
                } else if (op.kind == MirOpKind::Call) {
                    const auto& callee = *names.at(op.callee);
                    bool void_call = callee.external && callee.result_type == scalar_id(ScalarType::Unit);
                    out << "    ";
                    if (!void_call) out << result << " = ";
                    out << (callee.external ? callee.name : function_name(callee.name)) << "(";
                    for (size_t i = 0; i < op.inputs.size(); ++i) {
                        if (i) out << ", ";
                        out << value_name(op.inputs[i]);
                    }
                    out << ");\n";
                    if (void_call) out << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::Wrap) {
                    out << "    " << result << " = l001_wrap_" << op.arithmetic_op.substr(9)
                        << "_" << suffix(op.type) << "(" << value_name(op.inputs[0]) << ", "
                        << value_name(op.inputs[1]) << ");\n";
                } else if (op.kind == MirOpKind::Convert) {
                    out << "    " << result << " = (" << c_type(op.type, program) << ")"
                        << value_name(op.inputs[0]) << ";\n";
                } else if (op.kind == MirOpKind::NumParse) {
                    TypeId payload = *numeric_result_target(program, op.type);
                    ScalarType target = *scalar_from_id(payload);
                    bool signed_target = signed_integer_type(target);
                    out << "    { uint64_t l001_magnitude = 0; int l001_negative = 0;\n"
                        << "      int l001_error = l001_num_parse_decimal(" << value_name(op.inputs[0])
                        << ", (uint64_t)" << bound_c(target, false) << ", "
                        << (signed_target ? "1" : "0")
                        << ", &l001_magnitude, &l001_negative);\n"
                        << "      " << result << " = (" << c_type(op.type, program) << "){0};\n"
                        << "      if (l001_error) { " << result << ".l001_tag = 1U; "
                        << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = "
                        << "l001_error == 1 ? 0U : 1U; }\n"
                        << "      else { " << result << ".l001_tag = 0U;\n";
                    if (signed_target) {
                        out << "        " << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = "
                            << "l001_negative ? (l001_magnitude == (uint64_t)"
                            << bound_c(target, false) << " + UINT64_C(1) ? "
                            << bound_c(target, true) << " : (" << c_type(payload, program)
                            << ")(-(int64_t)l001_magnitude)) : ("
                            << c_type(payload, program) << ")l001_magnitude;\n";
                    } else {
                        out << "        " << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = ("
                            << c_type(payload, program) << ")l001_magnitude;\n";
                    }
                    out << "      }\n    }\n";
                } else if (op.kind == MirOpKind::NumConvert) {
                    TypeId payload = *numeric_result_target(program, op.type);
                    ScalarType target = *scalar_from_id(payload);
                    ScalarType source_type = *scalar_from_id(values.at(op.inputs[0]));
                    std::string value = value_name(op.inputs[0]);
                    std::string upper = bound_c(target, false);
                    std::string range;
                    if (floating_type(source_type)) {
                        unsigned width = integer_width(target);
                        unsigned exponent = signed_integer_type(target) ? width - 1 : width;
                        std::string high = "0x1p" + std::to_string(exponent) + "L";
                        std::string low = signed_integer_type(target) ? "-" + high : "0.0L";
                        range = "(long double)" + value + " < " + low +
                                " || (long double)" + value + " >= " + high;
                    } else if (signed_integer_type(source_type)) {
                        if (signed_integer_type(target))
                            range = "(int64_t)" + value + " < (int64_t)" + bound_c(target, true) +
                                    " || (int64_t)" + value + " > (int64_t)" + upper;
                        else range = value + " < 0 || (uint64_t)" + value + " > (uint64_t)" + upper;
                    } else range = "(uint64_t)" + value + " > (uint64_t)" + upper;
                    out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n";
                    if (floating_type(source_type))
                        out << "    if (!isfinite(" << value << ")) { " << result
                            << ".l001_tag = 1U; " << result
                            << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = 2U; }\n"
                            << "    else ";
                    else out << "    ";
                    out << "if (" << range << ") { " << result << ".l001_tag = 1U; "
                        << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = 1U; }\n"
                        << "    else { " << result << ".l001_tag = 0U; "
                        << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = ("
                        << c_type(payload, program) << ")" << value << "; }\n";
                } else if (op.kind == MirOpKind::NumFormat) {
                    ScalarType source_type = *scalar_from_id(values.at(op.inputs[0]));
                    std::string helper = floating_type(source_type) ?
                        (source_type == ScalarType::F32 ? "f32" : "f64") :
                        (signed_integer_type(source_type) ? "i64" : "u64");
                    out << "    " << result << " = l001_num_format_" << helper << "("
                        << value_name(op.inputs[0]) << ", " << line << ");\n";
                } else if (op.kind == MirOpKind::Text) {
                    if (op.arithmetic_op == "from_utf8") {
                        std::string bytes = value_name(op.inputs[0]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (!l001_valid_utf8(" << bytes << "->data, " << bytes
                            << "->length)) {\n"
                            << "        " << result << ".l001_tag = 1U;\n"
                            << "        " << result
                            << ".l001_payload.l001_variant_Err.l001_slot_0.l001_tag = 0U;\n"
                            << "    } else {\n"
                            << "        " << result << ".l001_tag = 0U;\n"
                            << "        " << result
                            << ".l001_payload.l001_variant_Ok.l001_slot_0 = "
                            << "l001_text_from_utf8(" << bytes << "->data, " << bytes
                            << "->length, " << line << ");\n"
                            << "    }\n";
                    } else {
                        out << "    " << result << " = l001_text_" << op.arithmetic_op << "(";
                        for (size_t i = 0; i < op.inputs.size(); ++i) {
                            if (i) out << ", ";
                            out << value_name(op.inputs[i]);
                        }
                        if (op.arithmetic_op == "clone" || op.arithmetic_op == "concat")
                            out << ", " << line;
                        out << ");\n";
                    }
                } else if (op.kind == MirOpKind::Console) {
                    bool error = op.arithmetic_op.starts_with("eprint_");
                    std::string kind = op.arithmetic_op.substr(error ? 7 : 6);
                    out << "    l001_console_print_" << kind << "("
                        << (error ? "stderr" : "stdout") << ", " << value_name(op.inputs[0])
                        << ", " << line << ");\n"
                        << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::Process) {
                    if (op.arithmetic_op == "arg_count") {
                        out << "    " << result << " = (size_t)l001_process_argc;\n";
                    } else {
                        std::string index = value_name(op.inputs[0]);
                        out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n"
                            << "    if (" << index << " < (size_t)l001_process_argc) {\n"
                            << "        const char *l001_arg = l001_process_argv[" << index << "];\n"
                            << "        " << result << ".l001_tag = 0U;\n"
                            << "        " << result << ".l001_payload.l001_variant_Some.l001_slot_0 = "
                            << "l001_text_from_utf8((const unsigned char *)l001_arg, "
                            << "strlen(l001_arg), " << line << ");\n"
                            << "    } else { " << result << ".l001_tag = 1U; }\n";
                    }
                } else if (op.kind == MirOpKind::Fs) {
                    bool reading = op.arithmetic_op.starts_with("read_");
                    bool bytes = op.arithmetic_op.ends_with("bytes");
                    std::string path = value_name(op.inputs[0]);
                    out << "    " << result << " = (" << c_type(op.type, program) << "){0};\n";
                    if (reading) {
                        out << "    { l001_fs_buffer l001_data = {NULL, 0, 0};\n"
                            << "      int l001_error = l001_fs_read(" << path << ", &l001_data);\n";
                        if (!bytes) {
                            out << "      l001_text l001_decoded = {0};\n";
                            out << "      if (!l001_error && !l001_valid_utf8(l001_data.data, l001_data.length)) "
                                   "l001_error = EILSEQ;\n";
                            out << "      if (!l001_error) l001_error = "
                                   "l001_text_try_copy_valid(l001_data.data, l001_data.length, "
                                   "&l001_decoded);\n";
                        }
                        out << "      if (l001_error) { free(l001_data.data); " << result
                            << ".l001_tag = 1U; " << result
                            << ".l001_payload.l001_variant_Err.l001_slot_0.l001_field_code = "
                            << "(int64_t)l001_error; }\n"
                            << "      else { " << result << ".l001_tag = 0U;\n";
                        if (bytes)
                            out << "        " << result
                                << ".l001_payload.l001_variant_Ok.l001_slot_0 = ("
                                << c_type(SemanticModel::intern_type("Array<U8>"), program)
                                << "){l001_data.data, l001_data.length, l001_data.capacity};\n";
                        else
                            out << "        " << result
                                << ".l001_payload.l001_variant_Ok.l001_slot_0 = l001_decoded;\n"
                                << "        free(l001_data.data);\n";
                        out << "      }\n    }\n";
                    } else {
                        std::string input = value_name(op.inputs[1]);
                        out << "    { int l001_error = l001_fs_write(" << path << ", "
                            << input << "->data, " << input << "->length);\n"
                            << "      if (l001_error) { " << result << ".l001_tag = 1U; "
                            << result << ".l001_payload.l001_variant_Err.l001_slot_0.l001_field_code = "
                            << "(int64_t)l001_error; }\n"
                            << "      else { " << result << ".l001_tag = 0U; "
                            << result << ".l001_payload.l001_variant_Ok.l001_slot_0 = 0; }\n"
                            << "    }\n";
                    }
                } else if (op.kind == MirOpKind::ArrayConstruct) {
                    std::string name = c_type(op.type, program);
                    out << "    " << result << " = " << name << "_new(" << op.inputs.size()
                        << ", " << line << ");\n";
                    for (size_t i = 0; i < op.inputs.size(); ++i)
                        out << "    " << result << ".data[" << i << "] = "
                            << value_name(op.inputs[i]) << ";\n";
                } else if (op.kind == MirOpKind::ArrayGet) {
                    TypeId borrowed = values.at(op.inputs[0]);
                    TypeId array{};
                    for (const auto& item : program.borrow_types)
                        if (item.type == borrowed) { array = item.base; break; }
                    out << "    " << result << " = " << c_type(array, program) << "_get("
                        << value_name(op.inputs[0]) << ", " << value_name(op.inputs[1])
                        << ", " << line << ");\n";
                } else if (op.kind == MirOpKind::ArraySet) {
                    TypeId borrowed = values.at(op.inputs[0]);
                    TypeId array{};
                    for (const auto& item : program.borrow_types)
                        if (item.type == borrowed) { array = item.base; break; }
                    out << "    " << c_type(array, program) << "_set("
                        << value_name(op.inputs[0]) << ", " << value_name(op.inputs[1])
                        << ", " << value_name(op.inputs[2]) << ", " << line << ");\n"
                        << "    " << result << " = 0;\n";
                } else if (op.kind == MirOpKind::ArrayCall) {
                    TypeId borrowed = values.at(op.inputs[0]);
                    TypeId array{};
                    for (const auto& item : program.borrow_types)
                        if (item.type == borrowed) { array = item.base; break; }
                    std::string pointer = value_name(op.inputs[0]);
                    std::string name = c_type(array, program);
                    if (op.arithmetic_op == "len" || op.arithmetic_op == "capacity")
                        out << "    " << result << " = " << pointer << "->"
                            << (op.arithmetic_op == "len" ? "length" : "capacity") << ";\n";
                    else if (op.arithmetic_op == "clone")
                        out << "    " << result << " = " << name << "_clone(" << pointer
                            << ", " << line << ");\n";
                    else if (op.arithmetic_op == "pop")
                        out << "    " << result << " = " << name << "_pop(" << pointer << ");\n";
                    else if (op.arithmetic_op == "sort")
                        out << "    " << name << "_sort(" << pointer << ");\n"
                               "    " << result << " = 0;\n";
                    else {
                        out << "    " << name << "_" << op.arithmetic_op << "(" << pointer
                            << ", " << value_name(op.inputs[1]) << ", " << line << ");\n"
                            << "    " << result << " = 0;\n";
                    }
                }
            }
            const auto& term = block.terminator;
            if (term.kind == MirTerminatorKind::Return) {
                out << "    return " << value_name(term.value) << ";\n";
            } else if (term.kind == MirTerminatorKind::Jump) {
                edge_assignments(term.true_target, term.true_arguments);
            } else if (term.kind == MirTerminatorKind::Branch) {
                out << "    if (" << value_name(term.value) << ") {\n";
                edge_assignments(term.true_target, term.true_arguments);
                out << "    } else {\n";
                edge_assignments(term.false_target, term.false_arguments);
                out << "    }\n";
            } else if (term.kind == MirTerminatorKind::Trap) {
                int line = source_line ? source_line(term.origin.span) :
                    static_cast<int>(source.line_column(term.origin.span.start).line);
                out << "    l001_panic(" << line << ", (const unsigned char*)"
                    << bytes_c(term.message) << ", " << term.message.size() << ");\n";
            }
        }
        out << "}\n";
        sections.function_definitions.emplace_back(function.symbol, body.str());
    }
    sections.entry_adapter = "int l001_process_argc = 0;\n"
        "char **l001_process_argv = NULL;\n"
        "int main(int argc, char **argv) {\n"
        "#ifdef _WIN32\n"
        "    if (_setmode(_fileno(stdout), _O_BINARY) == -1 ||\n"
        "        _setmode(_fileno(stderr), _O_BINARY) == -1) exit(103);\n"
        "#endif\n"
        "    l001_process_argc = argc > 0 ? argc - 1 : 0;\n"
        "    l001_process_argv = argc > 0 ? argv + 1 : argv;\n"
        "    return (int)l001_fn_main();\n}\n";
    return sections;
}

std::string emit_mir_c(const MirProgram& program, const SourceSnapshot& source) {
    auto sections = emit_mir_c_sections(program, source, false);
    std::string generated = sections.runtime_header + sections.prototypes;
    for (const auto& [symbol, definition] : sections.function_definitions) {
        (void)symbol;
        generated += definition;
    }
    return generated + sections.entry_adapter;
}

} // namespace l001
