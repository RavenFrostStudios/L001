// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "mir_internal.hpp"

#include <algorithm>
#include <charconv>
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
        for (const auto& h : kBuiltinHandles)
            register_place(SemanticModel::intern_type(h.name), h.name);
        for (const auto& [name, layout] : semantic_.arrays()) register_place(layout.type, name);
        for (const auto& [name, layout] : semantic_.maps()) register_place(layout.type, name);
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
        size_t test_ordinal = 0;
        for (const auto& declaration : semantic_.declarations()) {
            const auto& node = semantic_.node(declaration.node);
            if (node.kind == HirKind::Function) program.functions.push_back(function(declaration, node));
            else if (node.kind == HirKind::Test) program.functions.push_back(function(declaration, node, test_ordinal++));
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
        for (const auto& [name, layout] : semantic_.maps()) {
            (void)name;
            program.maps.push_back(layout);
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
                           !is_builtin_handle(*node.type) &&
                           !semantic_.record_layout(*node.type) &&
                           !semantic_.enum_layout(*node.type) &&
                           !semantic_.array_layout(*node.type) &&
                           !semantic_.map_layout(*node.type) && !borrow_types_.contains(*node.type)))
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
        if (type == text_type() || is_builtin_handle(type)) return true;
        if (semantic_.array_layout(type) || semantic_.map_layout(type)) return true;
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
             find_builtin_handle(base) ? std::string(find_builtin_handle(base)->name) :
             semantic_.record_layout(base) ? semantic_.record_layout(base)->name :
             semantic_.enum_layout(base) ? semantic_.enum_layout(base)->name :
             semantic_.array_layout(base) ? semantic_.array_layout(base)->name :
             semantic_.map_layout(base) ? semantic_.map_layout(base)->name : std::string("")));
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
        if (place.kind == HirKind::Index && place.children.size() == 2) {
            const auto& parent = semantic_.node(place.children[0]);
            size_t held = in_flight_.size();
            ValueId owner = place_borrow(parent, mut);
            hold_during_expression(owner);
            ValueId index = expression(semantic_.node(place.children[1]));
            hold_during_expression(index);
            MirOperation elem;
            elem.kind = MirOpKind::IndexBorrow;
            elem.type = target;
            elem.origin = place.origin;
            elem.inputs = {owner, index};
            refresh_in_flight(elem.inputs, held);
            ValueId pointer = add(std::move(elem));
            if (auto root = borrowed_roots_.find(owner); root != borrowed_roots_.end())
                borrowed_roots_[pointer] = root->second;
            if (auto temporary = borrowed_temporaries_.find(owner);
                temporary != borrowed_temporaries_.end())
                borrowed_temporaries_[pointer] = temporary->second;
            release_in_flight(held);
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
            bool is_result = input && output && input->variants.size() == 2 && output->variants.size() == 2 &&
                input->variants[0].name == "Ok" && input->variants[1].name == "Err" &&
                output->variants[0].name == "Ok" && output->variants[1].name == "Err" &&
                output->variants[1].payload == input->variants[1].payload;
            bool is_option = input && output && input->variants.size() == 2 && output->variants.size() == 2 &&
                input->variants[0].name == "Some" && input->variants[1].name == "None" &&
                output->variants[0].name == "Some" && output->variants[1].name == "None";
            if (!is_result && !is_option)
                throw std::logic_error("checked Result/Option propagation has invalid layout");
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
            MirOperation propagate;
            propagate.kind = MirOpKind::EnumConstruct;
            propagate.type = active_->result_type;
            propagate.origin = node.origin;
            if (is_result) {
                MirOperation error;
                error.kind = MirOpKind::EnumPayload;
                error.type = input->variants[1].payload[0];
                error.origin = node.origin;
                error.inputs = {locals_.at(temporary)};
                error.field_name = "Err";
                ValueId error_value = add(std::move(error));
                propagate.field_name = "Err";
                propagate.inputs = {error_value};
            } else {
                propagate.field_name = "None";
            }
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
            okay.field_name = is_result ? "Ok" : "Some";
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
            bool through_index = false;
            while (true) {
                if (root->kind == HirKind::FieldAccess && root->children.size() == 1)
                    root = &semantic_.node(root->children[0]);
                else if (root->kind == HirKind::Index && root->children.size() == 2) {
                    through_index = true;
                    root = &semantic_.node(root->children[0]);
                } else break;
            }
            bool borrowed_param = false;
            if (root->kind == HirKind::Name && root->resolved_symbol) {
                auto parameter = parameters_.find(*root->resolved_symbol);
                if (parameter != parameters_.end() &&
                    borrow_types_.contains(active_->parameters[parameter->second].type))
                    borrowed_param = true;
            }
            if (through_index || borrowed_param) {
                size_t held = in_flight_.size();
                ValueId pointer = place_borrow(node, false);
                hold_during_expression(pointer);
                MirOperation load;
                load.kind = MirOpKind::Deref;
                load.type = checked_type(node);
                load.origin = node.origin;
                load.inputs = {pointer};
                refresh_in_flight(load.inputs, held);
                ValueId result = add(std::move(load));
                drop_borrowed_temporaries(held, node.origin);
                release_in_flight(held);
                return result;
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
        if (node.kind == HirKind::MatchExpression) {
            return match_expression(node);
        }
        if (node.kind == HirKind::Call) {
            if (node.name == "panic")
                throw std::logic_error("panic must be a diverging statement");
            if (node.children.empty()) throw std::logic_error("MIR call has no callee");
            if (node.name == "test_assert") {
                size_t held = in_flight_.size();
                MirOperation op;
                op.kind = MirOpKind::Assert;
                op.type = scalar_id(ScalarType::Unit);
                op.origin = node.origin;
                op.arithmetic_op = "assert";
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
            if (node.name.starts_with("map_")) {
                size_t held = in_flight_.size();
                MirOperation op;
                op.kind = MirOpKind::MapCall;
                op.type = checked_type(node);
                op.origin = node.origin;
                op.arithmetic_op = node.name.substr(4);
                for (size_t i = 1; i < node.children.size(); ++i) {
                    ValueId value = expression(semantic_.node(node.children[i]));
                    op.inputs.push_back(value);
                    hold_during_expression(value);
                }
                refresh_in_flight(op.inputs, held);
                ValueId result = add(std::move(op));
                drop_borrowed_temporaries(held, node.origin);
                for (size_t idx = held; idx < in_flight_.size(); ++idx) {
                    if (in_flight_[idx].borrowed_root && in_flight_[idx].mutable_borrow) {
                        MirOperation deref;
                        deref.kind = MirOpKind::Deref;
                        deref.type = value_types_.at(locals_.at(*in_flight_[idx].borrowed_root));
                        deref.origin = node.origin;
                        deref.inputs = {locals_.at(*in_flight_[idx].root_pointer)};
                        locals_.insert_or_assign(*in_flight_[idx].borrowed_root, add(std::move(deref)));
                    }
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
            if (node.name.starts_with("console_") || node.name.starts_with("process_") ||
                node.name.starts_with("env_") || node.name.starts_with("path_") ||
                node.name.starts_with("math_")) {
                size_t held = in_flight_.size();
                MirOperation op;
                if (node.name.starts_with("console_")) {
                    op.kind = MirOpKind::Console;
                    op.arithmetic_op = node.name.substr(8);
                } else if (node.name.starts_with("process_")) {
                    op.kind = MirOpKind::Process;
                    op.arithmetic_op = node.name.substr(8);
                } else if (node.name.starts_with("env_")) {
                    op.kind = MirOpKind::Env;
                    op.arithmetic_op = node.name.substr(4);
                } else if (node.name.starts_with("path_")) {
                    op.kind = MirOpKind::Path;
                    op.arithmetic_op = node.name.substr(5);
                } else {
                    op.kind = MirOpKind::Math;
                    op.arithmetic_op = node.name.substr(5);
                }
                op.type = checked_type(node);
                op.origin = node.origin;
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
            if (node.name.starts_with("fs_") || node.name.starts_with("io_")) {
                size_t held = in_flight_.size();
                MirOperation op;
                bool is_io = node.name.starts_with("io_");
                op.kind = is_io ? MirOpKind::IoMock : MirOpKind::Fs;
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
                for (size_t idx = held; idx < in_flight_.size(); ++idx) {
                    if (in_flight_[idx].borrowed_root && in_flight_[idx].mutable_borrow) {
                        MirOperation deref;
                        deref.kind = MirOpKind::Deref;
                        deref.type = value_types_.at(locals_.at(*in_flight_[idx].borrowed_root));
                        deref.origin = node.origin;
                        deref.inputs = {locals_.at(*in_flight_[idx].root_pointer)};
                        locals_.insert_or_assign(*in_flight_[idx].borrowed_root, add(std::move(deref)));
                    }
                }
                release_in_flight(held);
                return result;
            }
            if (node.name.starts_with("tensor_")) {
                size_t held = in_flight_.size();
                MirOperation op;
                op.kind = MirOpKind::Tensor;
                op.type = checked_type(node);
                op.origin = node.origin;
                op.arithmetic_op = node.name.substr(7);
                for (size_t i = 1; i < node.children.size(); ++i) {
                    ValueId value = expression(semantic_.node(node.children[i]));
                    op.inputs.push_back(value);
                    hold_during_expression(value);
                }
                refresh_in_flight(op.inputs, held);
                ValueId result = add(std::move(op));
                drop_borrowed_temporaries(held, node.origin);
                for (size_t idx = held; idx < in_flight_.size(); ++idx) {
                    if (in_flight_[idx].borrowed_root && in_flight_[idx].mutable_borrow) {
                        MirOperation deref;
                        deref.kind = MirOpKind::Deref;
                        deref.type = value_types_.at(locals_.at(*in_flight_[idx].borrowed_root));
                        deref.origin = node.origin;
                        deref.inputs = {locals_.at(*in_flight_[idx].root_pointer)};
                        locals_.insert_or_assign(*in_flight_[idx].borrowed_root, add(std::move(deref)));
                    }
                }
                release_in_flight(held);
                return result;
            }
            if (node.name.starts_with("json_")) {
                size_t held = in_flight_.size();
                MirOperation op;
                op.kind = MirOpKind::Json;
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

    ValueId match_expression(const HirNode& node) {
        if (node.children.size() < 2) throw std::logic_error("invalid checked HIR match expression");
        const auto& subject = semantic_.node(node.children.front());
        ValueId selected = node.name == "move" ? consuming_subject(subject) : expression(subject);
        TypeId subject_type = checked_type(subject);
        const HirEnumLayout* enum_layout = semantic_.enum_layout(subject_type);
        auto outer = locals_;
        SymbolId subject_symbol{~static_cast<uint64_t>(node.id.value)};
        if (outer.contains(subject_symbol)) throw std::logic_error("MIR match expression symbol collision");
        locals_.emplace(subject_symbol, selected);
        auto incoming = locals_;
        struct Alive { BlockId end; std::map<SymbolId, ValueId> locals; ValueId value; };
        std::vector<Alive> alive;
        for (size_t i = 1; i < node.children.size(); ++i) {
            const auto& arm = semantic_.node(node.children[i]);
            if (arm.kind != HirKind::MatchArm || arm.children.size() != 2)
                throw std::logic_error("invalid HIR match expression arm");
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
                        !is_qualified_builtin_enum(enum_layout->name) ? qualified :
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
                    !is_qualified_builtin_enum(enum_layout->name) ? pattern.name :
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
            ValueId arm_value = expression(semantic_.node(arm.children[1]));
            cleanup_scopes(ownership_scopes_.size() - 1, arm);
            for (SymbolId symbol : lexical_scopes_.back()) locals_.erase(symbol);
            ownership_scopes_.pop_back();
            lexical_scopes_.pop_back();
            alive.push_back({current_, locals_, arm_value});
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
        auto join = with_locals(outer, node.origin);
        ValueId result = parameter(join.id, checked_type(node), node.origin);
        for (auto& edge : alive) {
            current_ = edge.end;
            locals_ = std::move(edge.locals);
            jump(join.id, outer, node.origin, edge.value);
        }
        current_ = join.id;
        locals_ = std::move(join.locals);
        return result;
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
                        !is_qualified_builtin_enum(enum_layout->name) ? qualified :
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
                    !is_qualified_builtin_enum(enum_layout->name) ? pattern.name :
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
                    size_t held = in_flight_.size();
                    ValueId value = expression(semantic_.node(stmt.children[1]));
                    hold_during_expression(value);
                    ValueId pointer = place_borrow(target, true);
                    hold_during_expression(pointer);
                    std::vector<ValueId> refreshed{value, pointer};
                    refresh_in_flight(refreshed, held);
                    value = refreshed[0];
                    pointer = refreshed[1];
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
                    release_in_flight(held);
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

    MirFunction function(const HirDeclaration& declaration, const HirNode& node,
                         std::optional<size_t> test_ordinal = std::nullopt) {
        if (!node.type) throw std::logic_error("M0 HIR function lacks result type");
        MirFunction fn;
        fn.symbol = declaration.symbol;
        fn.is_test = test_ordinal.has_value();
        fn.name = fn.is_test ? ("l001_test_" + std::to_string(*test_ordinal)) : node.name;
        if (fn.is_test) fn.test_name = node.name;
        fn.result_type = *node.type;
        fn.origin = node.origin;
        fn.exported_c = node.exported_c;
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
        if (!body)
            throw std::logic_error("checked HIR function body is missing");
        if (!statements(*body)) {
            if (!fn.is_test)
                throw std::logic_error("checked HIR function body has no return statement");
            MirOperation unit;
            unit.kind = MirOpKind::Constant;
            unit.type = scalar_id(ScalarType::Unit);
            unit.origin = node.origin;
            MirTerminator ret;
            ret.kind = MirTerminatorKind::Return;
            ret.origin = node.origin;
            ret.value = add(std::move(unit));
            block().terminator = std::move(ret);
        }
        active_ = nullptr;
        return fn;
    }
};

} // namespace

MirProgram lower_m0_mir(const SemanticModel& semantic, const SourceSnapshot& source) {
    MirProgram program = Lowerer(semantic, source).lower();
    program.type_layouts = compute_mir_layouts(program);
    return program;
}


} // namespace l001
