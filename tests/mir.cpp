// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "../compiler/mir.hpp"

#include <cstdlib>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace l001;

static int cases = 0;
static void require(bool okay, std::string_view message) {
    if (!okay) throw std::runtime_error(std::string(message));
}

static SourceOrigin origin() { return {{1}, {0, 1}, 0, 2, std::nullopt, {}}; }
static TypeId i32() { return SemanticModel::intern_type("I32"); }
static TypeId i64() { return SemanticModel::intern_type("I64"); }
static TypeId u32() { return SemanticModel::intern_type("U32"); }
static MirOperation constant(uint32_t id, TypeId type = i32()) {
    MirOperation op;
    op.kind = MirOpKind::Constant;
    op.result = {id};
    op.type = type;
    op.origin = origin();
    op.magnitude = 1;
    return op;
}
static MirTerminator ret(uint32_t id) {
    MirTerminator term;
    term.kind = MirTerminatorKind::Return;
    term.origin = origin();
    term.value = {id};
    return term;
}
static MirProgram base() {
    MirBlock block;
    block.id = {1};
    block.operations.push_back(constant(1));
    block.terminator = ret(1);
    MirFunction function;
    function.symbol = {3};
    function.name = "main";
    function.result_type = i32();
    function.origin = origin();
    function.entry = {1};
    function.blocks.push_back(block);
    return {{1}, 2, 10, {function}, {}, {}, {}};
}
static MirProgram record_base() {
    auto program = base();
    HirRecordLayout layout;
    layout.symbol = {7};
    layout.type = SemanticModel::intern_type("Point");
    layout.name = "Point";
    layout.origin = origin();
    layout.fields.push_back({"x", i32(), origin()});
    layout.copy = true;
    program.records.push_back(layout);
    MirOperation construct;
    construct.kind = MirOpKind::RecordConstruct;
    construct.result = {2};
    construct.type = layout.type;
    construct.origin = origin();
    construct.inputs = {{1}};
    construct.field_names = {"x"};
    program.functions[0].blocks[0].operations.push_back(construct);
    program.type_layouts = compute_mir_layouts(program);
    return program;
}
static MirProgram enum_base() {
    auto program = base();
    HirEnumLayout layout;
    layout.symbol = {8};
    layout.type = SemanticModel::intern_type("Choice");
    layout.name = "Choice";
    layout.origin = origin();
    layout.variants.push_back({"Some", {i32()}, origin()});
    layout.variants.push_back({"None", {}, origin()});
    layout.copy = true;
    program.enums.push_back(layout);
    MirOperation construct;
    construct.kind = MirOpKind::EnumConstruct;
    construct.result = {2};
    construct.type = layout.type;
    construct.origin = origin();
    construct.field_name = "Some";
    construct.inputs = {{1}};
    program.functions[0].blocks[0].operations.push_back(construct);
    MirOperation tag;
    tag.kind = MirOpKind::EnumTag;
    tag.result = {3};
    tag.type = u32();
    tag.origin = origin();
    tag.inputs = {{2}};
    program.functions[0].blocks[0].operations.push_back(tag);
    MirOperation payload;
    payload.kind = MirOpKind::EnumPayload;
    payload.result = {4};
    payload.type = i32();
    payload.origin = origin();
    payload.inputs = {{2}};
    payload.field_name = "Some";
    program.functions[0].blocks[0].operations.push_back(payload);
    program.type_layouts = compute_mir_layouts(program);
    return program;
}
static MirProgram array_base() {
    auto program = base();
    TypeId array = SemanticModel::intern_type("Array<I32>");
    TypeId borrowed = SemanticModel::intern_type("&Array<I32>");
    program.arrays.push_back({array, i32(), "Array<I32>", origin()});
    program.borrow_types.push_back({borrowed, array, false});
    MirOperation construct;
    construct.kind = MirOpKind::ArrayConstruct;
    construct.result = {2};
    construct.type = array;
    construct.origin = origin();
    construct.inputs = {{1}};
    auto& operations = program.functions[0].blocks[0].operations;
    operations.push_back(construct);
    MirOperation borrow;
    borrow.kind = MirOpKind::Borrow;
    borrow.result = {3};
    borrow.type = borrowed;
    borrow.origin = origin();
    borrow.inputs = {{2}};
    operations.push_back(borrow);
    operations.push_back(constant(4, SemanticModel::intern_type("USize")));
    MirOperation get;
    get.kind = MirOpKind::ArrayGet;
    get.result = {5};
    get.type = i32();
    get.origin = origin();
    get.inputs = {{3}, {4}};
    operations.push_back(get);
    program.type_layouts = compute_mir_layouts(program);
    return program;
}
static MirProgram owned_base() {
    auto program = base();
    TypeId text = SemanticModel::intern_type("Text");
    SymbolId owner{21};
    program.functions[0].owners.push_back({owner, text, origin(), false});
    MirOperation literal;
    literal.kind = MirOpKind::Constant;
    literal.result = {2};
    literal.type = text;
    literal.origin = origin();
    literal.text_bytes = "owned";
    program.functions[0].blocks[0].operations.push_back(literal);
    MirOperation own;
    own.kind = MirOpKind::Own;
    own.result = {3};
    own.type = SemanticModel::intern_type("Unit");
    own.origin = origin();
    own.owner = owner;
    own.inputs = {{2}};
    program.functions[0].blocks[0].operations.push_back(own);
    MirOperation drop = own;
    drop.kind = MirOpKind::Drop;
    drop.result = {4};
    program.functions[0].blocks[0].operations.push_back(drop);
    return program;
}
static void bad(std::string_view label, std::string_view code,
                const std::function<void(MirProgram&)>& mutate) {
    MirProgram program = base();
    mutate(program);
    bool caught = false;
    try { verify_mir(program); }
    catch (const MirVerificationError& error) { caught = error.code == code; }
    if (!caught) throw std::runtime_error(std::string(label) + " did not raise " + std::string(code));
    ++cases;
}

int main() {
    try {
        verify_mir(base());
        ++cases;
        verify_mir(record_base());
        ++cases;
        verify_mir(enum_base());
        ++cases;
        verify_mir(array_base());
        ++cases;
        {
            auto record = record_base();
            const auto& layout = record.type_layouts.at(0);
            require(layout.kind == MirLayoutKind::Record && layout.size == 4 &&
                    layout.alignment == 4 && layout.fields == std::vector<MirLayoutField>{{"x", 0}},
                    "record target layout metadata is wrong");
            ++cases;
        }
        {
            auto enumeration = enum_base();
            const auto& layout = enumeration.type_layouts.at(0);
            require(layout.kind == MirLayoutKind::Enum && layout.size == 8 &&
                    layout.alignment == 4 && layout.tag_offset == 0 &&
                    layout.payload_offset == 4 && layout.variants.size() == 2 &&
                    layout.variants[0].payload_offsets == std::vector<size_t>{0},
                    "enum target layout metadata is wrong");
            ++cases;
        }
        {
            auto array = array_base();
            const auto& layout = array.type_layouts.at(0);
            require(layout.kind == MirLayoutKind::Array && layout.size == 24 &&
                    layout.alignment == 8 && layout.fields ==
                    std::vector<MirLayoutField>{{"data", 0}, {"length", 8}, {"capacity", 16}},
                    "Array target layout metadata is wrong");
            ++cases;
        }
        {
            auto stale = record_base();
            stale.type_layouts[0].size = 8;
            bool rejected = false;
            try { verify_mir(stale); }
            catch (const MirVerificationError& error) { rejected = error.code == "L001-MIR-010"; }
            require(rejected, "stale target layout metadata was accepted");
            ++cases;
        }
        verify_mir(owned_base());
        ++cases;
        {
            auto program = owned_base();
            program.functions[0].blocks[0].operations.pop_back();
            bool rejected = false;
            try { verify_mir(program); }
            catch (const MirVerificationError& error) { rejected = error.code == "L001-MIR-009"; }
            require(rejected, "missing owned drop was not rejected");
            ++cases;
        }
        {
            auto program = base();
            TypeId text = SemanticModel::intern_type("Text");
            SymbolId parameter{22};
            program.functions[0].parameters.push_back({parameter, "value", text, origin()});
            program.functions[0].owners.push_back({parameter, text, origin(), true});
            bool rejected = false;
            try { verify_mir(program); }
            catch (const MirVerificationError& error) { rejected = error.code == "L001-MIR-009"; }
            require(rejected, "missing parameter drop was not rejected");
            ++cases;
        }
        {
            auto program = owned_base();
            MirOperation duplicate = program.functions[0].blocks[0].operations.back();
            duplicate.result = {5};
            program.functions[0].blocks[0].operations.push_back(duplicate);
            bool rejected = false;
            try { verify_mir(program); }
            catch (const MirVerificationError& error) { rejected = error.code == "L001-MIR-009"; }
            require(rejected, "double owned drop was not rejected");
            ++cases;
        }
        {
            auto transfers = base();
            TypeId text = SemanticModel::intern_type("Text");
            SymbolId owner{20};
            transfers.functions[0].owners.push_back({owner, text, origin(), false});
            MirOperation literal;
            literal.kind = MirOpKind::Constant;
            literal.result = {2};
            literal.type = text;
            literal.origin = origin();
            literal.text_bytes = "owned";
            transfers.functions[0].blocks[0].operations.push_back(literal);
            MirOperation own;
            own.kind = MirOpKind::Own;
            own.result = {3};
            own.type = SemanticModel::intern_type("Unit");
            own.origin = origin();
            own.owner = owner;
            own.inputs = {{2}};
            transfers.functions[0].blocks[0].operations.push_back(own);
            MirOperation move;
            move.kind = MirOpKind::Move;
            move.result = {4};
            move.type = literal.type;
            move.origin = origin();
            move.owner = owner;
            move.inputs = {{2}};
            transfers.functions[0].blocks[0].operations.push_back(move);
            MirOperation discarded;
            discarded.kind = MirOpKind::DropValue;
            discarded.result = {5};
            discarded.type = SemanticModel::intern_type("Unit");
            discarded.origin = origin();
            discarded.inputs = {{4}};
            transfers.functions[0].blocks[0].operations.push_back(discarded);
            MirOperation moved_drop = discarded;
            moved_drop.kind = MirOpKind::Drop;
            moved_drop.result = {6};
            moved_drop.owner = owner;
            moved_drop.inputs = {{2}};
            transfers.functions[0].blocks[0].operations.push_back(moved_drop);
            verify_mir(transfers);
            ++cases;
        }
        {
            auto check_bad_array = [&](std::string_view label, const std::function<void(MirProgram&)>& mutate) {
                auto program = array_base();
                mutate(program);
                bool rejected = false;
                try { verify_mir(program); }
                catch (const MirVerificationError& error) { rejected = error.code == "L001-MIR-007"; }
                require(rejected, label);
                ++cases;
            };
            check_bad_array("owned array get rejected", [](auto& p) {
                TypeId text = SemanticModel::intern_type("Text");
                p.arrays[0].element = text;
                p.functions[0].blocks[0].operations[0].type = text;
                p.functions[0].blocks[0].operations[0].text_bytes = "a";
                p.functions[0].blocks[0].operations.back().type = text;
            });
            check_bad_array("borrow array element", [](auto& p) {
                TypeId ref = SemanticModel::intern_type("&I32");
                p.borrow_types.push_back({ref, i32(), false});
                p.arrays[0].element = ref;
            });
            check_bad_array("array constructor element", [](auto& p) {
                p.arrays[0].element = i64();
            });
            check_bad_array("array index result", [](auto& p) {
                p.functions[0].blocks[0].operations.back().type = i64();
            });
            check_bad_array("mutable array operation through shared borrow", [](auto& p) {
                MirOperation push;
                push.kind = MirOpKind::ArrayCall;
                push.result = {6};
                push.type = SemanticModel::intern_type("Unit");
                push.origin = origin();
                push.inputs = {{3}, {1}};
                push.arithmetic_op = "push";
                p.functions[0].blocks[0].operations.push_back(push);
            });
            check_bad_array("array clone result type", [](auto& p) {
                MirOperation clone;
                clone.kind = MirOpKind::ArrayCall;
                clone.result = {6};
                clone.type = i32();
                clone.origin = origin();
                clone.inputs = {{3}};
                clone.arithmetic_op = "clone";
                p.functions[0].blocks[0].operations.push_back(clone);
            });
        }
        {
            auto check_bad_record = [&](std::string_view label, const std::function<void(MirProgram&)>& mutate) {
                auto program = record_base();
                mutate(program);
                bool rejected = false;
                try { verify_mir(program); }
                catch (const MirVerificationError& error) { rejected = error.code == "L001-MIR-007"; }
                require(rejected, label);
                ++cases;
            };
            check_bad_record("record field count", [](auto& p) {
                p.functions[0].blocks[0].operations.back().field_names.clear();
            });
            check_bad_record("record field name", [](auto& p) {
                p.functions[0].blocks[0].operations.back().field_names[0] = "missing";
            });
            check_bad_record("record field type", [](auto& p) {
                p.records[0].fields[0].type = i64();
            });
            check_bad_record("recursive record layout", [](auto& p) {
                p.records[0].fields[0].type = p.records[0].type;
            });
        }
        {
            auto check_bad_enum = [&](std::string_view label, const std::function<void(MirProgram&)>& mutate) {
                auto program = enum_base();
                mutate(program);
                bool rejected = false;
                try { verify_mir(program); }
                catch (const MirVerificationError& error) { rejected = error.code == "L001-MIR-007"; }
                require(rejected, label);
                ++cases;
            };
            check_bad_enum("enum constructor arity", [](auto& p) {
                p.functions[0].blocks[0].operations[1].inputs.clear();
            });
            check_bad_enum("enum constructor variant", [](auto& p) {
                p.functions[0].blocks[0].operations[1].field_name = "Missing";
            });
            check_bad_enum("enum payload type", [](auto& p) {
                p.functions[0].blocks[0].operations[3].type = i64();
            });
            check_bad_enum("enum tag type", [](auto& p) {
                p.functions[0].blocks[0].operations[2].type = i32();
            });
            check_bad_enum("recursive enum layout", [](auto& p) {
                p.enums[0].variants[0].payload[0] = p.enums[0].type;
            });
            check_bad_enum("pending owned cleanup", [](auto& p) {
                p.enums[0].requires_cleanup = true;
            });
        }
        bad("missing terminator", "L001-MIR-003", [](auto& p) {
            p.functions[0].blocks[0].terminator.kind = MirTerminatorKind::None;
        });
        bad("unknown terminator", "L001-MIR-003", [](auto& p) {
            p.functions[0].blocks[0].terminator.kind = static_cast<MirTerminatorKind>(99);
        });
        bad("return with successor", "L001-MIR-003", [](auto& p) {
            p.functions[0].blocks[0].terminator.true_target = {2};
        });
        bad("missing entry", "L001-MIR-003", [](auto& p) { p.functions[0].entry = {9}; });
        bad("missing successor", "L001-MIR-004", [](auto& p) {
            auto& term = p.functions[0].blocks[0].terminator;
            term.kind = MirTerminatorKind::Jump;
            term.value = {};
            term.true_target = {9};
        });
        bad("wrong return type", "L001-MIR-004", [](auto& p) { p.functions[0].result_type = i64(); });
        bad("unavailable load", "L001-MIR-006", [](auto& p) {
            auto& term = p.functions[0].blocks[0].terminator;
            term.value = {9};
        });
        bad("unavailable operand", "L001-MIR-006", [](auto& p) {
            MirOperation check;
            check.kind = MirOpKind::Check;
            check.type = i32();
            check.origin = origin();
            check.inputs = {{9}, {1}};
            check.arithmetic_op = "+";
            p.functions[0].blocks[0].operations.push_back(check);
        });
        bad("move type mismatch", "L001-MIR-009", [](auto& p) {
            MirOperation move;
            move.kind = MirOpKind::Move;
            move.result = {2};
            move.type = i64();
            move.origin = origin();
            move.inputs = {{1}};
            p.functions[0].blocks[0].operations.push_back(move);
        });
        bad("duplicate value", "L001-MIR-005", [](auto& p) {
            p.functions[0].blocks[0].operations.push_back(constant(1));
        });
        bad("unknown operation", "L001-MIR-007", [](auto& p) {
            auto op = constant(2);
            op.kind = static_cast<MirOpKind>(99);
            p.functions[0].blocks[0].operations.push_back(op);
        });
        bad("unchecked operation", "L001-MIR-007", [](auto& p) {
            auto& ops = p.functions[0].blocks[0].operations;
            ops.push_back(constant(2));
            MirOperation add;
            add.kind = MirOpKind::Binary;
            add.result = {3};
            add.type = i32();
            add.origin = origin();
            add.inputs = {{1}, {2}};
            add.arithmetic_op = "+";
            ops.push_back(add);
        });
        bad("mismatched check", "L001-MIR-007", [](auto& p) {
            auto& ops = p.functions[0].blocks[0].operations;
            ops.push_back(constant(2));
            MirOperation check;
            check.kind = MirOpKind::Check;
            check.type = i32();
            check.origin = origin();
            check.inputs = {{1}, {2}};
            check.arithmetic_op = "+";
            ops.push_back(check);
            MirOperation sub;
            sub.kind = MirOpKind::Binary;
            sub.result = {3};
            sub.type = i32();
            sub.origin = origin();
            sub.inputs = {{1}, {2}};
            sub.arithmetic_op = "-";
            ops.push_back(sub);
        });
        bad("check without source link", "L001-MIR-007", [](auto& p) {
            auto& ops = p.functions[0].blocks[0].operations;
            ops.push_back(constant(2));
            MirOperation check;
            check.kind = MirOpKind::Check;
            check.type = i32();
            check.origin = origin();
            check.inputs = {{1}, {2}};
            check.arithmetic_op = "+";
            ops.push_back(check);
        });
        bad("bad source origin", "L001-MIR-008", [](auto& p) {
            p.functions[0].blocks[0].operations[0].origin.file = {99};
        });
        bad("call signature mismatch", "L001-MIR-007", [](auto& p) {
            MirOperation call;
            call.kind = MirOpKind::Call;
            call.result = {2};
            call.type = i32();
            call.origin = origin();
            call.callee = {3};
            call.inputs = {{1}};
            p.functions[0].blocks[0].operations.push_back(call);
        });
        bad("entry arguments", "L001-MIR-004", [](auto& p) {
            p.functions[0].blocks[0].parameters.push_back({{2}, i32(), origin()});
        });
        {
            auto p = base();
            MirBlock second;
            second.id = {2};
            second.parameters.push_back({{2}, i32(), origin()});
            second.terminator = ret(2);
            auto& function = p.functions[0];
            function.blocks.push_back(second);
            auto& term = function.blocks[0].terminator;
            term.kind = MirTerminatorKind::Jump;
            term.value = {};
            term.true_target = {2};
            term.true_arguments = {{1}};
            verify_mir(p);
            ++cases;
            auto mismatched = p;
            mismatched.functions[0].blocks[1].parameters[0].type = i64();
            bool rejected = false;
            try { verify_mir(mismatched); }
            catch (const MirVerificationError& error) { rejected = error.code == "L001-MIR-004"; }
            require(rejected, "successor type mismatch");
            ++cases;
            auto cross_block = p;
            cross_block.functions[0].blocks[1].terminator.value = {1};
            rejected = false;
            try { verify_mir(cross_block); }
            catch (const MirVerificationError& error) { rejected = error.code == "L001-MIR-006"; }
            require(rejected, "cross-block unavailable load");
            ++cases;
        }
        bad("branch condition type", "L001-MIR-004", [](auto& p) {
            auto& function = p.functions[0];
            MirBlock second;
            second.id = {2};
            second.operations.push_back(constant(2));
            second.terminator = ret(2);
            function.blocks.push_back(second);
            auto& term = function.blocks[0].terminator;
            term.kind = MirTerminatorKind::Branch;
            term.value = {1};
            term.true_target = {2};
            term.false_target = {2};
        });
        {
            SourceSnapshot source("module x; fn main() -> I32 { return 1 + 2; }", "mir.l001");
            auto syntax = parse_cst(lex(source));
            auto semantic = SemanticModel::build(source, syntax);
            for (const auto& node : semantic.nodes())
                if (node.kind == HirKind::Literal || node.kind == HirKind::Binary)
                    semantic.annotate_type(node.origin.span, node.kind, i32(), OwnershipMode::Copy);
            auto lowered = lower_m0_mir(semantic, source);
            verify_mir(lowered);
            const auto& operations = lowered.functions.at(0).blocks.at(0).operations;
            require(operations.size() == 4, "M0 MIR operation count");
            require(operations[0].kind == MirOpKind::Constant && operations[0].magnitude == 1,
                    "left operand sequencing");
            require(operations[1].kind == MirOpKind::Constant && operations[1].magnitude == 2,
                    "right operand sequencing");
            require(operations[2].kind == MirOpKind::Check &&
                    operations[2].origin.synthetic_from.has_value() &&
                    operations[2].origin.synthetic_pass == "m0-mir-lowering", "check source origin");
            require(operations[3].kind == MirOpKind::Binary, "checked operation sequencing");
            std::string generated = emit_mir_c(lowered, source);
            auto check_at = generated.find("(void)l001_add_i32");
            auto add_at = generated.find("l001_v_3 = l001_v_1 + l001_v_2");
            require(check_at != std::string::npos && add_at != std::string::npos && check_at < add_at,
                    "C check precedes arithmetic");
            ++cases;
            bool wrong_snapshot = false;
            std::string changed = source.bytes();
            changed[0] = 'M';
            SourceSnapshot mismatched(changed, "mir.l001");
            try { emit_mir_c(lowered, mismatched); }
            catch (const std::logic_error&) { wrong_snapshot = true; }
            require(wrong_snapshot, "same-length wrong source passed MIR emission");
            ++cases;
            lowered.functions[0].blocks[0].terminator.kind = MirTerminatorKind::None;
            bool guarded = false;
            try { emit_mir_c(lowered, source); }
            catch (const MirVerificationError&) { guarded = true; }
            require(guarded, "C emission bypassed MIR verifier");
            ++cases;
        }
        std::cout << "MIR verifier and lowering checks passed\nL001_CASES=" << cases << "\n";
    } catch (const std::exception& error) {
        std::cerr << "MIR case " << cases + 1 << " failed: " << error.what() << "\n";
        return EXIT_FAILURE;
    }
}
