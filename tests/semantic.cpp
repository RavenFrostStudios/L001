// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "../compiler/semantic.hpp"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace l001;

static int cases = 0;
static void require(bool condition, std::string_view message) {
    if (!condition) throw std::runtime_error(std::string(message));
}

struct Fixture {
    SourceSnapshot source;
    Cst syntax;
    SemanticModel semantic;

    Fixture(std::string text, std::string path)
        : source(std::move(text), std::move(path)),
          syntax(parse_cst(lex(source))),
          semantic(SemanticModel::build(source, syntax)) {}
};

static SymbolId declaration(const SemanticModel& model, std::string_view qualified) {
    for (const auto& entry : model.declarations())
        if (entry.qualified_name == qualified) return entry.symbol;
    throw std::runtime_error("missing declaration " + std::string(qualified));
}

static const HirNode& first(const SemanticModel& model, HirKind kind) {
    for (const auto& node : model.nodes()) if (node.kind == kind) return node;
    throw std::runtime_error("missing HIR kind");
}

int main() {
    try {
        const std::string original =
            "/// docs\nmodule app;\nfn twice(value: I32) -> I32 { return value + value; }\n";
        Fixture base(original, "src/app.l001");
        Fixture edited("/// docs\nmodule app;\nfn twice(value: I32) -> I32 { return value * 2; }\n",
                       "src/app.l001");
        auto twice = declaration(base.semantic, "app.twice");
        require(twice == declaration(edited.semantic, "app.twice"), "body edit changed symbol ID");
        require(base.semantic.document_hash() != edited.semantic.document_hash(), "body edit did not change document hash");
        require(base.semantic.file_id() == edited.semantic.file_id(), "same path changed FileId");
        require(base.semantic.module_id() == edited.semantic.module_id(), "same module changed ModuleId");
        ++cases;

        Fixture formatted("module app;\n\n// note\nfn twice ( value : I32 ) -> I32 { return value + value; }\n",
                          "src/app.l001");
        require(twice == declaration(formatted.semantic, "app.twice"), "formatting changed symbol ID");
        require(base.semantic.document_hash() != formatted.semantic.document_hash(), "formatting did not change document hash");
        ++cases;

        Fixture renamed("module app; fn doubled(value: I32) -> I32 { return value + value; }",
                        "src/app.l001");
        require(twice != declaration(renamed.semantic, "app.doubled"), "rename retained symbol ID");
        ++cases;

        Fixture module_moved("module other; fn twice(value: I32) -> I32 { return value + value; }",
                             "src/app.l001");
        require(twice != declaration(module_moved.semantic, "other.twice"), "module move retained symbol ID");
        require(base.semantic.module_id() != module_moved.semantic.module_id(), "module move retained ModuleId");
        ++cases;

        Fixture file_moved(original, "src/moved.l001");
        require(twice == declaration(file_moved.semantic, "app.twice"), "same-module file move changed symbol ID");
        require(base.semantic.file_id() != file_moved.semantic.file_id(), "file move retained FileId");
        ++cases;

        const auto& function = first(base.semantic, HirKind::Function);
        size_t function_start = original.find("fn twice");
        size_t function_end = original.find('}', function_start) + 1;
        require(function.origin.span.start == function_start && function.origin.span.end == function_end,
                "function origin span");
        require(function.origin.file == base.semantic.file_id(), "function FileId");
        require(function.origin.document_hash == base.semantic.document_hash(), "origin document hash");
        require(base.syntax.nodes[function.origin.syntax_node].kind == CstKind::Function,
                "origin CST link");
        ++cases;

        for (size_t i = 0; i < base.semantic.nodes().size(); ++i) {
            const auto& node = base.semantic.nodes()[i];
            require(node.id.value == i + 1, "snapshot-local NodeId sequence");
            require(node.origin.file == base.semantic.file_id(), "node source file");
            require(node.origin.document_hash == base.semantic.document_hash(), "node source version");
            require(node.origin.span.end <= base.source.bytes().size(), "node source span bounds");
            require(node.origin.span.start <= node.origin.span.end, "node source span order");
            require(!node.origin.synthetic_from, "unexpected synthetic origin");
            require(node.specifications.preconditions.empty() && node.specifications.postconditions.empty() &&
                    node.specifications.invariants.empty(), "future specification slot not empty");
            require(node.verification_status == "not_requested", "compilation claimed verification");
        }
        require(base.semantic.node(function.id).id == function.id, "NodeId lookup");
        require(base.semantic.origin(function.id).span.start == function_start, "source-map lookup");
        ++cases;

        const auto& parameter = first(base.semantic, HirKind::Parameter);
        require(parameter.type == SemanticModel::intern_type("I32"), "parameter TypeId");
        require(parameter.ownership == OwnershipMode::Copy, "scalar Copy mode");
        require(parameter.resolved_symbol == base.semantic.parameter_symbol(twice, "value"),
                "parameter symbol identity");
        require(parameter.resolved_symbol == edited.semantic.parameter_symbol(twice, "value"),
                "parameter body-edit stability");
        ++cases;

        Fixture rich("module app; record Item { value: I32 } "
                     "fn read(item: &Item, out: &mut Array<Result<I32, Text>>) -> I32 !{io, ffi} "
                     "{ return 1; }", "src/rich.l001");
        const auto& rich_function = first(rich.semantic, HirKind::Function);
        require(rich_function.declared_effects.size() == 2 && rich_function.declared_effects[0] == "io" &&
                rich_function.declared_effects[1] == "ffi", "declared effect slots");
        require(rich_function.inferred_effects.empty(), "inferred effects are not fabricated");
        bool borrowed = false, mutable_borrowed = false, nominal_resolved = false;
        SymbolId item = declaration(rich.semantic, "app.Item");
        for (const auto& node : rich.semantic.nodes()) {
            if (node.kind != HirKind::Parameter && node.kind != HirKind::Type) continue;
            borrowed |= node.ownership == OwnershipMode::SharedBorrow;
            mutable_borrowed |= node.ownership == OwnershipMode::MutableBorrow;
            nominal_resolved |= node.kind == HirKind::Type && node.resolved_symbol == item;
        }
        require(borrowed && mutable_borrowed && nominal_resolved, "ownership and nominal type slots");
        ++cases;

        require(SemanticModel::intern_type("I32") != SemanticModel::intern_type("&I32"),
                "borrow and value TypeIds alias");
        require(SemanticModel::intern_type("Result<I32,Text>") ==
                SemanticModel::intern_type("Result<I32,Text>"), "TypeId nondeterministic");
        ++cases;

        Fixture generic("module app; fn f(value: Option<I32>) -> Result<I32, Bool> "
                        "{ return Ok(1); }", "src/generic.l001");
        const auto* option = generic.semantic.enum_layout("Option<I32>");
        const auto* result = generic.semantic.enum_layout("Result<I32,Bool>");
        require(option && result && option->builtin && result->builtin, "builtin sum layouts missing");
        require(option->variants.size() == 2 && option->variants[0].name == "Some" &&
                option->variants[0].payload == std::vector<TypeId>{SemanticModel::intern_type("I32")} &&
                option->variants[1].name == "None", "Option layout shape");
        require(result->variants.size() == 2 && result->variants[0].name == "Ok" &&
                result->variants[1].name == "Err", "Result layout shape");
        bool generic_symbol = false;
        for (const auto& node : generic.semantic.nodes())
            if (node.kind == HirKind::Type && node.type == option->type &&
                node.resolved_symbol == option->symbol) generic_symbol = true;
        require(generic_symbol, "builtin sum Type HIR lacks resolved identity");
        ++cases;

        Fixture owned_sum("module app; fn f(value: Option<Text>) -> I32 { return 0; }",
                          "src/owned-sum.l001");
        const auto* owned = owned_sum.semantic.enum_layout("Option<Text>");
        require(owned && owned->builtin && !owned->copy && owned->requires_cleanup,
                "owned payload was marked Copy or lost cleanup hook");
        ++cases;

        size_t use_offset = original.find("value +");
        Span use{use_offset, use_offset + 5};
        auto parameter_symbol = base.semantic.resolve_parameter(twice, "value", use);
        require(parameter_symbol == parameter.resolved_symbol, "shared parameter resolution");
        bool reference_resolved = false;
        for (const auto& node : base.semantic.nodes())
            if (node.kind == HirKind::Name && node.origin.span.start == use_offset &&
                node.resolved_symbol == parameter_symbol) reference_resolved = true;
        require(reference_resolved, "name use missing resolved symbol");
        base.semantic.annotate_type(use, HirKind::Name, SemanticModel::intern_type("I32"),
                                    OwnershipMode::Copy);
        require(base.semantic.dump().find("type=" +
                std::to_string(SemanticModel::intern_type("I32").value)) != std::string::npos,
                "readable typed HIR dump");
        ++cases;

        Fixture calls("module app; fn helper() -> I32 { return 1; } "
                      "fn main() -> I32 { return helper(); }", "src/calls.l001");
        size_t call_offset = calls.source.bytes().find("helper();");
        auto resolved = calls.semantic.resolve_function("helper", {call_offset, call_offset + 8});
        require(resolved == declaration(calls.semantic, "app.helper"), "shared function resolution");
        bool call_linked = false;
        for (const auto& node : calls.semantic.nodes())
            if (node.kind == HirKind::Call && node.resolved_symbol == resolved) call_linked = true;
        require(call_linked, "call HIR missing resolved symbol");
        ++cases;

        Fixture structured("module app; fn f(n: I32) -> I32 { "
                           "for i in 0 .. n { if i > 0 { return i; } } return 0; }",
                           "src/structured.l001");
        first(structured.semantic, HirKind::For);
        first(structured.semantic, HirKind::IfStatement);
        require(structured.semantic.nodes().size() == structured.syntax.nodes.size(),
                "syntax-to-HIR origin coverage");
        ++cases;

        bool rejected = false;
        SourceSnapshot bad_source("module app; fn f() -> I32 { let x = ; }", "bad.l001");
        auto bad_syntax = parse_cst(lex(bad_source));
        try { SemanticModel::build(bad_source, bad_syntax); }
        catch (const std::invalid_argument&) { rejected = true; }
        require(rejected, "malformed syntax entered semantic model");
        ++cases;

        rejected = false;
        SourceSnapshot altered("moduLE app; fn f() -> I32 { return 1; }", "same-size.l001");
        SourceSnapshot valid("module app; fn f() -> I32 { return 1; }", "same-size.l001");
        auto valid_syntax = parse_cst(lex(valid));
        try { SemanticModel::build(altered, valid_syntax); }
        catch (const std::invalid_argument&) { rejected = true; }
        require(rejected, "mismatched source entered semantic model");
        ++cases;

        std::cout << "semantic identity and source-map checks passed\nL001_CASES=" << cases << "\n";
    } catch (const std::exception& error) {
        std::cerr << "semantic case " << cases + 1 << " failed: " << error.what() << "\n";
        return EXIT_FAILURE;
    }
}
