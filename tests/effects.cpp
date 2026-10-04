// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "../compiler/semantic.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

using namespace l001;

int main() {
    SourceSnapshot source(
        "module effects;\n"
        "extern \"C\" fn native() -> I32 !{ffi};\n"
        "fn caller() -> I32 !{ffi} { return native(); }\n", "effects.l001");
    auto syntax = parse_cst(lex(source));
    if (!syntax.errors.empty()) throw std::runtime_error("fixture did not parse");
    auto model = SemanticModel::build(source, syntax);
    model.analyze_effects(syntax);
    bool extern_marked = false, call_marked = false, caller_inferred = false;
    for (const auto& node : model.nodes()) {
        if (node.kind == HirKind::ExternFunction)
            extern_marked = node.ffi_trust_boundary && node.inferred_effects == std::vector<std::string>{"ffi"};
        if (node.kind == HirKind::Call) call_marked = node.ffi_trust_boundary;
        if (node.kind == HirKind::Function)
            caller_inferred = node.inferred_effects == std::vector<std::string>{"ffi"};
    }
    if (!extern_marked || !call_marked || !caller_inferred)
        throw std::runtime_error("FFI trust boundary or transitive effect missing in HIR");
    std::cout << "L001_CASES=3\n";
}
