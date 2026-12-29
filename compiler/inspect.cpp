// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "inspect.hpp"
#include "scalar.hpp"

#include <algorithm>
#include <deque>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <vector>

namespace l001 {
namespace {

std::string quote(std::string_view value) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out = "\"";
    for (unsigned char byte : value) {
        if (byte == '"' || byte == '\\') { out += '\\'; out += static_cast<char>(byte); }
        else if (byte == '\n') out += "\\n";
        else if (byte == '\r') out += "\\r";
        else if (byte == '\t') out += "\\t";
        else if (byte < 0x20) {
            out += "\\u00";
            out += digits[byte >> 4]; out += digits[byte & 15];
        } else out += static_cast<char>(byte);
    }
    return out + '"';
}

std::string hex(uint64_t value) { return module_hash_hex(value); }

std::string_view kind_name(InspectionKind kind) {
    switch (kind) {
    case InspectionKind::Symbol: return "symbol";
    case InspectionKind::Callers: return "callers";
    case InspectionKind::Layout: return "layout";
    case InspectionKind::Cost: return "cost";
    }
    return "unknown";
}

struct Truncation {
    std::set<std::string> reasons;
    size_t omitted_at_least = 0;
    void mark(std::string reason, size_t omitted = 0) {
        reasons.insert(std::move(reason));
        omitted_at_least += omitted;
    }
    std::string json() const {
        std::ostringstream out;
        out << "{\"truncated\":" << (!reasons.empty() ? "true" : "false")
            << ",\"reasons\":[";
        bool first = true;
        for (const auto& reason : reasons) {
            if (!first) out << ',';
            first = false;
            out << quote(reason);
        }
        out << "],\"omitted_at_least\":" << omitted_at_least << '}';
        return out.str();
    }
};

std::string envelope(InspectionKind kind, std::string_view query, std::string_view result,
                     const Truncation& truncation, std::string_view code = {},
                     std::string_view message = {}, int version = 1) {
    std::ostringstream out;
    out << "{\"schema_version\":" << version << ",\"kind\":" << quote(kind_name(kind))
        << ",\"query\":" << quote(query)
        << ",\"status\":" << quote(code.empty() ? "ok" : "error")
        << ",\"result\":" << (code.empty() ? std::string(result) : "null")
        << ",\"error\":";
    if (code.empty()) out << "null";
    else out << "{\"code\":" << quote(code) << ",\"message\":" << quote(message) << '}';
    out << ",\"truncation\":" << truncation.json() << "}\n";
    return out.str();
}

std::string clipped_utf8(std::string_view text, size_t limit, bool& clipped) {
    if (text.size() <= limit) return std::string(text);
    size_t end = limit;
    while (end > 0 && end < text.size() &&
           (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) --end;
    clipped = true;
    return std::string(text.substr(0, end));
}

MetadataSummary bounded_summary(const MetadataSummary& item, size_t max_items,
                                Truncation& truncation) {
    MetadataSummary view = item;
    bool clipped = false;
    view.signature = clipped_utf8(view.signature, 2048, clipped);
    if (clipped) truncation.mark("signature_bytes");
    auto cap = [&](auto& values) {
        if (values.size() > max_items) {
            truncation.mark("summary_items", values.size() - max_items);
            values.resize(max_items);
        }
    };
    cap(view.parameters);
    cap(view.callees);
    cap(view.referenced_types);
    return view;
}

const MetadataSummary* find_summary(const SymbolMetadata& metadata, std::string_view query,
                                    int version = 1) {
    for (const auto& item : metadata.functions)
        if (item.qualified_name == query) return &item;
    for (const auto& item : metadata.types)
        if (item.qualified_name == query) return &item;
    if (version == 2)
        for (const auto& item : metadata.constants)
            if (item.qualified_name == query) return &item;
    return nullptr;
}

struct SourceView {
    const std::string& bytes;
    const Cst& syntax;
};

SourceView source_for(const MetadataSummary& item, const SourceSnapshot& source,
                      const Cst& syntax, const ModuleBundle* bundle) {
    if (bundle) {
        for (const auto& [name, unit] : bundle->units) {
            (void)name;
            if (unit.path.string() == item.source_file) return {unit.source, unit.syntax};
        }
    } else if (source.path() == item.source_file) return {source.bytes(), syntax};
    throw std::logic_error("inspection source snapshot is unavailable");
}

std::optional<std::string_view> body_for(const MetadataSummary& item,
                                         const SourceSnapshot& source, const Cst& syntax,
                                         const ModuleBundle* bundle) {
    if (item.kind != "function" && item.kind != "constant") return std::nullopt;
    auto view = source_for(item, source, syntax, bundle);
    for (size_t id : view.syntax.nodes[view.syntax.root].children) {
        const auto& node = view.syntax.nodes[id];
        if ((node.kind != CstKind::Function && node.kind != CstKind::Constant) ||
            node.span.start != item.source_span.start ||
            node.span.end != item.source_span.end || node.children.empty()) continue;
        const auto& body = view.syntax.nodes[node.children.back()];
        if (item.kind == "function" && body.kind != CstKind::Block) continue;
        return std::string_view(view.bytes).substr(body.span.start, body.span.end - body.span.start);
    }
    throw std::logic_error("checked function body lacks original CST node");
}

std::string symbol_result(const InspectionRequest& request, const MetadataSummary& target,
                          const SymbolMetadata& metadata, const SourceSnapshot& source,
                          const Cst& syntax, const ModuleBundle* bundle,
                          Truncation& truncation) {
    std::ostringstream out;
    out << "{\"summary\":"
        << metadata_summary_json(bounded_summary(target, request.max_items, truncation), request.metadata_version);
    out << ",\"body\":";
    bool body_clipped = false;
    if (request.include_body) {
        if (auto body = body_for(target, source, syntax, bundle)) {
            std::string selected = clipped_utf8(*body, request.max_body_bytes, body_clipped);
            out << quote(selected);
            if (body_clipped) truncation.mark("body_bytes");
        } else out << "null";
    } else out << "null";
    out << ",\"body_truncated\":" << (body_clipped ? "true" : "false");
    out << ",\"expanded\":[";
    if (request.depth > 0 && target.kind == "function") {
        std::map<SymbolId, const MetadataSummary*> by_symbol;
        for (const auto& item : metadata.functions) by_symbol.emplace(item.symbol, &item);
        std::set<SymbolId> seen{target.symbol};
        std::deque<std::pair<SymbolId, size_t>> pending;
        for (const auto& callee : target.callees)
            if (callee.symbol && seen.insert(*callee.symbol).second)
                pending.emplace_back(*callee.symbol, 1);
        size_t emitted = 0;
        while (!pending.empty() && emitted < request.max_items) {
            auto [symbol, level] = pending.front(); pending.pop_front();
            auto found = by_symbol.find(symbol);
            if (found == by_symbol.end()) continue;
            if (emitted++) out << ',';
            out << metadata_summary_json(bounded_summary(*found->second, request.max_items, truncation),
                                         request.metadata_version);
            if (level >= request.depth) continue;
            for (const auto& callee : found->second->callees)
                if (callee.symbol && seen.insert(*callee.symbol).second)
                    pending.emplace_back(*callee.symbol, level + 1);
        }
        if (!pending.empty()) truncation.mark("item_limit", pending.size());
    }
    out << "]}";
    return out.str();
}

struct CallerSite {
    std::string caller;
    SymbolId symbol;
    std::string file;
    Span span;
    LineColumn start, end;
};

std::string callers_result(const InspectionRequest& request, const MetadataSummary& target,
                           const SymbolMetadata& metadata, const SourceSnapshot& source,
                           const Cst& syntax, const SemanticModel& semantic,
                           const ModuleBundle* bundle, Truncation& truncation) {
    std::vector<CallerSite> callers;
    for (size_t id = 0; id < syntax.nodes.size(); ++id) {
        const auto& call = syntax.nodes[id];
        if (call.kind != CstKind::Call) continue;
        const auto& hir = semantic.nodes()[id];
        if (!hir.resolved_symbol) continue;
        auto callee = metadata.checked_symbol_map.find(*hir.resolved_symbol);
        if (callee == metadata.checked_symbol_map.end() || callee->second.second != target.symbol) continue;
        std::optional<SymbolId> caller_symbol;
        for (size_t top : syntax.nodes[syntax.root].children) {
            const auto& owner = syntax.nodes[top];
            if (owner.kind == CstKind::Function && owner.span.start <= call.span.start &&
                owner.span.end >= call.span.end)
                caller_symbol = semantic.nodes()[top].resolved_symbol;
        }
        if (!caller_symbol) throw std::logic_error("resolved call lacks a function owner");
        auto owner = metadata.checked_symbol_map.find(*caller_symbol);
        if (owner == metadata.checked_symbol_map.end())
            throw std::logic_error("resolved caller lacks original symbol identity");
        CallerSite site{owner->second.first, owner->second.second, source.path(), call.span, {}, {}};
        if (bundle) {
            const auto* origin = bundle->origin_at(call.span);
            if (!origin) throw std::logic_error("resolved call lacks module source origin");
            const auto& unit = bundle->units.at(origin->module);
            site.file = unit.path.string();
            site.span = bundle->original_span(call.span);
            SourceSnapshot original(unit.source, site.file);
            site.start = original.line_column(site.span.start);
            site.end = original.line_column(site.span.end);
        } else {
            site.start = source.line_column(site.span.start);
            site.end = source.line_column(site.span.end);
        }
        callers.push_back(std::move(site));
    }
    std::sort(callers.begin(), callers.end(), [](const auto& a, const auto& b) {
        return std::tie(a.file, a.span.start, a.caller) < std::tie(b.file, b.span.start, b.caller);
    });
    if (callers.size() > request.max_items)
        truncation.mark("item_limit", callers.size() - request.max_items);
    std::ostringstream out;
    out << "{\"target\":" << quote(target.qualified_name)
        << ",\"symbol_id\":" << quote(hex(target.symbol.value)) << ",\"callers\":[";
    for (size_t i = 0; i < std::min(callers.size(), request.max_items); ++i) {
        const auto& site = callers[i];
        if (i) out << ',';
        out << "{\"caller\":" << quote(site.caller)
            << ",\"symbol_id\":" << quote(hex(site.symbol.value))
            << ",\"source_file\":" << quote(site.file)
            << ",\"source_span\":{\"start\":" << site.span.start
            << ",\"end\":" << site.span.end
            << ",\"line\":" << site.start.line
            << ",\"column\":" << site.start.column
            << ",\"end_line\":" << site.end.line
            << ",\"end_column\":" << site.end.column << "}}";
    }
    out << "]}";
    return out.str();
}

std::string layout_result(const InspectionRequest& request, const SymbolMetadata& metadata,
                          const MirProgram& mir, const ModuleBundle* bundle,
                          Truncation& truncation) {
    if (auto scalar = scalar_from_name(request.query)) {
        auto dimensions = mir_builtin_dimensions(scalar_id(*scalar));
        if (!dimensions) throw std::logic_error("verified scalar lacks target dimensions");
        return "{\"type_name\":" + quote(request.query) + ",\"type_id\":" +
            quote(hex(scalar_id(*scalar).value)) + ",\"target_model\":" +
            quote(mir.target_layout_model) +
            ",\"public_abi\":false,\"kind\":\"scalar\",\"size\":" +
            std::to_string(dimensions->first) + ",\"alignment\":" +
            std::to_string(dimensions->second) +
            ",\"ownership\":\"copy\",\"tag_offset\":null,\"payload_offset\":null,"
            "\"fields\":[],\"variants\":[]}";
    }
    const MetadataSummary* summary = find_summary(metadata, request.query, request.metadata_version);
    std::string lookup = request.query;
    std::string ownership = "unknown";
    if (summary && (summary->kind == "record" || summary->kind == "enum")) {
        ownership = summary->ownership;
        size_t dot = request.query.rfind('.');
        std::string module = request.query.substr(0, dot);
        std::string bare = request.query.substr(dot + 1);
        lookup = bundle ? module_mangle(module, bare) : bare;
    } else if (request.query == "Text") {
        auto dimensions = mir_builtin_dimensions(SemanticModel::intern_type("Text"));
        if (!dimensions) throw std::logic_error("verified Text lacks target dimensions");
        return "{\"type_name\":\"Text\",\"type_id\":" +
            quote(hex(SemanticModel::intern_type("Text").value)) +
            ",\"target_model\":" + quote(mir.target_layout_model) +
            ",\"public_abi\":false,\"kind\":\"text\",\"size\":" +
            std::to_string(dimensions->first) + ",\"alignment\":" +
            std::to_string(dimensions->second) + ","
            "\"ownership\":\"owned\",\"tag_offset\":null,\"payload_offset\":null,"
            "\"fields\":[],\"variants\":[]}";
    }
    const MirTypeLayout* layout = nullptr;
    for (const auto& record : mir.records)
        if (record.name == lookup)
            for (const auto& item : mir.type_layouts) if (item.type == record.type) layout = &item;
    for (const auto& enumeration : mir.enums)
        if (enumeration.name == lookup)
            for (const auto& item : mir.type_layouts) if (item.type == enumeration.type) layout = &item;
    for (const auto& array : mir.arrays)
        if (array.name == lookup) {
            ownership = "owned";
            for (const auto& item : mir.type_layouts) if (item.type == array.type) layout = &item;
        }
    for (const auto& map : mir.maps)
        if (map.name == lookup) {
            ownership = "owned";
            for (const auto& item : mir.type_layouts) if (item.type == map.type) layout = &item;
        }
    if (!layout) return {};
    std::string_view kind = layout->kind == MirLayoutKind::Record ? "record" :
                            layout->kind == MirLayoutKind::Enum ? "enum" :
                            layout->kind == MirLayoutKind::Array ? "array" : "map";
    std::ostringstream out;
    out << "{\"type_name\":" << quote(request.query)
        << ",\"type_id\":" << quote(hex(layout->type.value))
        << ",\"target_model\":" << quote(mir.target_layout_model)
        << ",\"public_abi\":false,\"kind\":" << quote(kind)
        << ",\"size\":" << layout->size << ",\"alignment\":" << layout->alignment
        << ",\"ownership\":" << quote(ownership)
        << ",\"tag_offset\":";
    if (layout->kind == MirLayoutKind::Enum) out << layout->tag_offset; else out << "null";
    out << ",\"payload_offset\":";
    if (layout->kind == MirLayoutKind::Enum) out << layout->payload_offset; else out << "null";
    out << ",\"fields\":[";
    if (layout->fields.size() > request.max_items)
        truncation.mark("item_limit", layout->fields.size() - request.max_items);
    for (size_t i = 0; i < std::min(layout->fields.size(), request.max_items); ++i) {
        if (i) out << ',';
        out << "{\"name\":" << quote(layout->fields[i].name)
            << ",\"offset\":" << layout->fields[i].offset << '}';
    }
    out << "],\"variants\":[";
    if (layout->variants.size() > request.max_items)
        truncation.mark("item_limit", layout->variants.size() - request.max_items);
    for (size_t i = 0; i < std::min(layout->variants.size(), request.max_items); ++i) {
        const auto& variant = layout->variants[i];
        if (i) out << ',';
        out << "{\"name\":" << quote(variant.name)
            << ",\"size\":" << variant.size
            << ",\"alignment\":" << variant.alignment
            << ",\"payload_offsets\":[";
        if (variant.payload_offsets.size() > request.max_items)
            truncation.mark("item_limit", variant.payload_offsets.size() - request.max_items);
        for (size_t j = 0; j < std::min(variant.payload_offsets.size(), request.max_items); ++j) {
            if (j) out << ',';
            out << variant.payload_offsets[j];
        }
        out << "]}";
    }
    out << "]}";
    return out.str();
}

struct CostSite {
    std::string kind;
    std::string operation;
    SourceOrigin origin;
    bool external_unknown = false;
};

std::string cost_site_json(const CostSite& site, const MetadataSummary& target,
                           const SourceSnapshot& source, const ModuleBundle* bundle) {
    std::string file = target.source_file;
    Span span = site.origin.span;
    bool mapped = false;
    if (bundle) {
        if (const auto* origin = bundle->origin_at(span)) {
            const auto& unit = bundle->units.at(origin->module);
            file = unit.path.string();
            span = bundle->original_span(span);
            mapped = true;
        }
    } else if (span.end <= source.bytes().size()) mapped = true;
    std::ostringstream out;
    out << "{\"kind\":" << quote(site.kind)
        << ",\"operation\":" << quote(site.operation)
        << ",\"cost_knowledge\":"
        << quote(site.external_unknown ? "unknown_external" : "known_site")
        << ",\"source_file\":" << quote(file) << ",\"source_span\":";
    if (!mapped) out << "null";
    else {
        SourceSnapshot original(bundle ? bundle->units.at(bundle->origin_at(site.origin.span)->module).source
                                       : source.bytes(), file);
        auto start = original.line_column(span.start);
        auto end = original.line_column(span.end);
        out << "{\"start\":" << span.start << ",\"end\":" << span.end
            << ",\"line\":" << start.line << ",\"column\":" << start.column
            << ",\"end_line\":" << end.line << ",\"end_column\":" << end.column << '}';
    }
    out << '}';
    return out.str();
}

std::string cost_result(const InspectionRequest& request, const MetadataSummary& target,
                        const SymbolMetadata& metadata, const SourceSnapshot& source,
                        const SemanticModel& semantic, const MirProgram& mir,
                        const ModuleBundle* bundle, Truncation& truncation) {
    std::vector<CostSite> intent, lowered;
    auto add = [](std::vector<CostSite>& sites, std::string kind, std::string operation,
                  const SourceOrigin& origin, bool external_unknown = false) {
        sites.push_back({std::move(kind), std::move(operation), origin, external_unknown});
    };
    auto call_name = [&](auto&& self, const HirNode& node) -> std::string {
        if (node.kind == HirKind::Name) return node.name;
        if (node.kind == HirKind::FieldAccess && node.children.size() == 1) {
            auto base = self(self, semantic.node(node.children.front()));
            if (!base.empty()) return base + "." + node.name;
        }
        return {};
    };
    for (const auto& declaration : semantic.declarations()) {
        auto mapped = metadata.checked_symbol_map.find(declaration.symbol);
        if (mapped == metadata.checked_symbol_map.end() || mapped->second.second != target.symbol)
            continue;
        const auto& function = semantic.node(declaration.node);
        if (function.kind != HirKind::Function) continue;
        auto visit = [&](auto&& self, const HirNode& node) -> void {
            if (node.kind == HirKind::ArrayExpression)
                add(intent, "allocation", "array_literal", node.origin);
            if (node.kind == HirKind::Assignment)
                add(intent, "mutation", "assignment", node.origin);
            if (node.kind == HirKind::Call && !node.children.empty()) {
                auto name = call_name(call_name, semantic.node(node.children.front()));
                if (name == "std.text.clone" || name == "std.array.clone" || name == "std.map.clone")
                    add(intent, "explicit_clone", name, node.origin);
                if (name == "std.array.reserve") add(intent, "reserve", name, node.origin);
                if (name == "std.array.push" || name == "std.map.insert") add(intent, "growth", name, node.origin);
                if (name == "std.array.push" || name == "std.array.reserve" ||
                    name == "std.array.pop" || name == "std.array.sort" ||
                    name == "std.map.insert" || name == "std.map.remove" || name == "std.map.clear" ||
                    name == "std.tensor.backward" || name == "std.tensor.zero_grad" ||
                    name == "std.tensor.sgd_step" || name == "std.tensor.adamw_step" ||
                    name == "std.tensor.clip_grad_norm" ||
                    name.starts_with("std.io.mock_set_"))
                    add(intent, "mutation", name, node.origin);
                if (name == "std.text.concat" || name == "std.text.from_utf8" ||
                    name == "std.text.to_bytes" || name == "std.text.slice_utf8" ||
                    name == "std.text.trim" || name == "std.text.split" ||
                    name == "std.array.clone" || name == "std.map.clone" || name == "std.map.keys" ||
                    name.starts_with("std.num.format_") ||
                    name == "std.process.arg" || name == "std.env.get" || name == "std.env.current_dir" ||
                    name == "std.path.join" || name == "std.path.file_name" ||
                    name == "std.path.parent" || name == "std.path.extension" ||
                    name == "std.fs.read_bytes" ||
                    name == "std.fs.read_text" || name == "std.fs.open_read" ||
                    name == "std.fs.open_write" || name == "std.fs.read_chunk" ||
                    name == "std.fs.list_dir" || name.starts_with("std.io.") ||
                    (name.starts_with("std.tensor.") && name != "std.tensor.rows" &&
                     name != "std.tensor.cols" && name != "std.tensor.is_f64" &&
                     name != "std.tensor.is_gpu" && name != "std.tensor.gpu_available" &&
                     name != "std.tensor.zero_grad" && name != "std.tensor.sgd_step" &&
                     name != "std.tensor.adamw_step" && name != "std.tensor.grad_norm" &&
                     name != "std.tensor.clip_grad_norm" &&
                     name != "std.tensor.item_f64" && name != "std.tensor.item_f32" &&
                     name != "std.tensor.argmax_row"))
                    add(intent, "allocation", name, node.origin);
                if (name == "panic") add(intent, "trap", name, node.origin);
                if (node.ffi_trust_boundary)
                    add(intent, "native_call", name, node.origin, true);
            }
            for (auto child : node.children) self(self, semantic.node(child));
        };
        for (auto child : function.children)
            if (semantic.node(child).kind == HirKind::Block) visit(visit, semantic.node(child));
        break;
    }
    std::set<SymbolId> native;
    for (const auto& function : mir.functions)
        if (function.external) native.insert(function.symbol);
    for (const auto& function : mir.functions) {
        auto mapped = metadata.checked_symbol_map.find(function.symbol);
        if (mapped == metadata.checked_symbol_map.end() || mapped->second.second != target.symbol)
            continue;
        for (const auto& block : function.blocks) {
            for (const auto& op : block.operations) {
                switch (op.kind) {
                case MirOpKind::Drop:
                case MirOpKind::DropValue:
                    add(lowered, "drop", op.kind == MirOpKind::Drop ? "drop_owner" : "drop_value", op.origin);
                    break;
                case MirOpKind::StoreRef:
                case MirOpKind::ArraySet:
                    add(lowered, "mutation", op.kind == MirOpKind::StoreRef ? "store_ref" : "array_set", op.origin);
                    break;
                case MirOpKind::Copy:
                    if (op.origin.syntax_node < semantic.nodes().size() &&
                        semantic.nodes()[op.origin.syntax_node].kind == HirKind::Assignment)
                        add(lowered, "mutation", "local_assignment", op.origin);
                    break;
                case MirOpKind::Check:
                    add(lowered, "trap", op.arithmetic_op.empty() ? "check" : op.arithmetic_op, op.origin);
                    break;
                case MirOpKind::Assert:
                    add(lowered, "trap", "test_assert", op.origin);
                    break;
                case MirOpKind::Call:
                    if (native.contains(op.callee)) add(lowered, "native_call", "extern_c", op.origin, true);
                    break;
                case MirOpKind::Text:
                    if (op.arithmetic_op == "clone") {
                        add(lowered, "explicit_clone", "text_clone", op.origin);
                        add(lowered, "retain", "text_retain_if_owned", op.origin);
                    } else if (op.arithmetic_op == "concat" || op.arithmetic_op == "from_utf8" ||
                               op.arithmetic_op == "to_bytes" || op.arithmetic_op == "slice_utf8" ||
                               op.arithmetic_op == "trim" || op.arithmetic_op == "split")
                        add(lowered, "allocation", "text_" + op.arithmetic_op, op.origin);
                    break;
                case MirOpKind::ArrayConstruct:
                    add(lowered, "allocation", "array_construct", op.origin); break;
                case MirOpKind::ArrayCall:
                    if (op.arithmetic_op == "clone") {
                        add(lowered, "explicit_clone", "array_clone", op.origin);
                        add(lowered, "allocation", "array_clone_storage", op.origin);
                    } else if (op.arithmetic_op == "push" || op.arithmetic_op == "reserve" ||
                               op.arithmetic_op == "extend") {
                        add(lowered, op.arithmetic_op == "reserve" ? "reserve" : "growth",
                            "array_" + op.arithmetic_op, op.origin);
                        add(lowered, "mutation", "array_" + op.arithmetic_op, op.origin);
                    } else if (op.arithmetic_op == "pop" || op.arithmetic_op == "sort")
                        add(lowered, "mutation", "array_" + op.arithmetic_op, op.origin);
                    break;
                case MirOpKind::MapCall:
                    if (op.arithmetic_op == "clone") {
                        add(lowered, "explicit_clone", "map_clone", op.origin);
                        add(lowered, "allocation", "map_clone_storage", op.origin);
                    } else if (op.arithmetic_op == "keys") {
                        add(lowered, "allocation", "map_keys", op.origin);
                    } else if (op.arithmetic_op == "insert") {
                        add(lowered, "growth", "map_insert", op.origin);
                        add(lowered, "mutation", "map_insert", op.origin);
                    } else if (op.arithmetic_op == "remove" || op.arithmetic_op == "clear") {
                        add(lowered, "mutation", "map_" + op.arithmetic_op, op.origin);
                    }
                    break;
                case MirOpKind::NumFormat:
                    add(lowered, "allocation", op.arithmetic_op, op.origin); break;
                case MirOpKind::Process:
                    if (op.arithmetic_op == "arg") add(lowered, "allocation", "process_arg", op.origin);
                    break;
                case MirOpKind::Env:
                    add(lowered, "allocation", "env_" + op.arithmetic_op, op.origin);
                    break;
                case MirOpKind::Path:
                    if (op.arithmetic_op != "is_absolute")
                        add(lowered, "allocation", "path_" + op.arithmetic_op, op.origin);
                    break;
                case MirOpKind::Fs:
                    if (op.arithmetic_op.starts_with("read_") || op.arithmetic_op.starts_with("open_") ||
                        op.arithmetic_op == "list_dir")
                        add(lowered, "allocation", "fs_" + op.arithmetic_op, op.origin);
                    break;
                case MirOpKind::IoMock:
                    if (op.arithmetic_op.starts_with("mock_set_"))
                        add(lowered, "mutation", "io_" + op.arithmetic_op, op.origin);
                    add(lowered, "allocation", "io_" + op.arithmetic_op, op.origin);
                    break;
                case MirOpKind::Tensor:
                    if (op.arithmetic_op == "backward" || op.arithmetic_op == "zero_grad" ||
                        op.arithmetic_op == "sgd_step" || op.arithmetic_op == "adamw_step" ||
                        op.arithmetic_op == "clip_grad_norm")
                        add(lowered, "mutation", "tensor_" + op.arithmetic_op, op.origin);
                    if (op.arithmetic_op != "rows" && op.arithmetic_op != "cols" &&
                        op.arithmetic_op != "is_f64" && op.arithmetic_op != "is_gpu" &&
                        op.arithmetic_op != "gpu_available" && op.arithmetic_op != "zero_grad" &&
                        op.arithmetic_op != "sgd_step" && op.arithmetic_op != "adamw_step" &&
                        op.arithmetic_op != "grad_norm" && op.arithmetic_op != "clip_grad_norm" &&
                        op.arithmetic_op != "item_f64" && op.arithmetic_op != "item_f32" &&
                        op.arithmetic_op != "argmax_row")
                        add(lowered, "allocation", "tensor_" + op.arithmetic_op, op.origin);
                    break;
                case MirOpKind::Json:
                    if (op.arithmetic_op != "kind" && op.arithmetic_op != "as_bool" &&
                        op.arithmetic_op != "as_i64" && op.arithmetic_op != "as_f64" &&
                        op.arithmetic_op != "len")
                        add(lowered, "allocation", "json_" + op.arithmetic_op, op.origin);
                    break;
                default: break;
                }
            }
            if (block.terminator.kind == MirTerminatorKind::Trap)
                add(lowered, "trap", "trap_terminator", block.terminator.origin);
        }
        break;
    }
    auto site_array = [&](const std::vector<CostSite>& sites) {
        if (sites.size() > request.max_items)
            truncation.mark("item_limit", sites.size() - request.max_items);
        std::ostringstream out;
        out << '[';
        for (size_t i = 0; i < std::min(sites.size(), request.max_items); ++i) {
            if (i) out << ',';
            out << cost_site_json(sites[i], target, source, bundle);
        }
        out << ']';
        return out.str();
    };
    std::ostringstream out;
    out << "{\"target\":" << quote(target.qualified_name)
        << ",\"symbol_id\":" << quote(hex(target.symbol.value))
        << ",\"source_intent\":{\"sites\":" << site_array(intent) << "}"
        << ",\"lowered_facts\":{\"sites\":" << site_array(lowered) << "}"
        << ",\"transitive_cost\":{\"time\":\"unknown\",\"space\":\"unknown\","
           "\"allocation_count\":\"unknown\"}"
        << ",\"backend_observations\":{\"status\":\"not_collected\"}"
        << ",\"runtime_measurements\":{\"status\":\"not_run\"}}";
    return out.str();
}

std::string_view op_name(MirOpKind kind) {
    switch (kind) {
    case MirOpKind::Constant: return "constant";
    case MirOpKind::ParameterLoad: return "parameter_load";
    case MirOpKind::Copy: return "copy";
    case MirOpKind::Move: return "move";
    case MirOpKind::Own: return "own";
    case MirOpKind::Drop: return "drop";
    case MirOpKind::DropValue: return "drop_value";
    case MirOpKind::Borrow: return "borrow";
    case MirOpKind::Deref: return "deref";
    case MirOpKind::StoreRef: return "store_ref";
    case MirOpKind::FieldBorrow: return "field_borrow";
    case MirOpKind::IndexBorrow: return "index_borrow";
    case MirOpKind::Check: return "check";
    case MirOpKind::Assert: return "assert";
    case MirOpKind::Unary: return "unary";
    case MirOpKind::Binary: return "binary";
    case MirOpKind::Compare: return "compare";
    case MirOpKind::Call: return "call";
    case MirOpKind::Wrap: return "wrap";
    case MirOpKind::Convert: return "convert";
    case MirOpKind::Text: return "text";
    case MirOpKind::Console: return "console";
    case MirOpKind::Process: return "process";
    case MirOpKind::Env: return "env";
    case MirOpKind::Path: return "path";
    case MirOpKind::Fs: return "fs";
    case MirOpKind::IoMock: return "io_mock";
    case MirOpKind::Tensor: return "tensor";
    case MirOpKind::Json: return "json";
    case MirOpKind::Math: return "math";
    case MirOpKind::NumParse: return "num_parse";
    case MirOpKind::NumConvert: return "num_convert";
    case MirOpKind::NumFormat: return "num_format";
    case MirOpKind::ArrayConstruct: return "array_construct";
    case MirOpKind::ArrayGet: return "array_get";
    case MirOpKind::ArraySet: return "array_set";
    case MirOpKind::ArrayCall: return "array_call";
    case MirOpKind::MapCall: return "map_call";
    case MirOpKind::RecordConstruct: return "record_construct";
    case MirOpKind::RecordField: return "record_field";
    case MirOpKind::EnumConstruct: return "enum_construct";
    case MirOpKind::EnumTag: return "enum_tag";
    case MirOpKind::EnumPayload: return "enum_payload";
    }
    return "unknown";
}

std::string_view term_name(MirTerminatorKind kind) {
    switch (kind) {
    case MirTerminatorKind::None: return "none";
    case MirTerminatorKind::Return: return "return";
    case MirTerminatorKind::Jump: return "jump";
    case MirTerminatorKind::Branch: return "branch";
    case MirTerminatorKind::Trap: return "trap";
    }
    return "unknown";
}

} // namespace

InspectionOutput inspect_checked(const InspectionRequest& request,
                                 const SymbolMetadata& metadata,
                                 const SourceSnapshot& source,
                                 const Cst& syntax,
                                 const SemanticModel& semantic,
                                 const MirProgram& mir,
                                 const ModuleBundle* bundle) {
    Truncation truncation;
    std::string result;
    if (request.kind == InspectionKind::Layout) {
        result = layout_result(request, metadata, mir, bundle, truncation);
    } else {
        const auto* target = find_summary(metadata, request.query, request.metadata_version);
        if (target && request.kind == InspectionKind::Symbol)
            result = symbol_result(request, *target, metadata, source, syntax, bundle, truncation);
        else if (target && (target->kind == "function" || target->kind == "extern_function") &&
                 request.kind == InspectionKind::Callers)
            result = callers_result(request, *target, metadata, source, syntax, semantic,
                                    bundle, truncation);
        else if (target && (target->kind == "function" || target->kind == "extern_function") &&
                 request.kind == InspectionKind::Cost)
            result = cost_result(request, *target, metadata, source, semantic, mir, bundle, truncation);
    }
    if (result.empty()) {
        InspectionOutput error;
        error.status = 1;
        error.code = "L001-QUERY-001";
        error.message = "unknown " + std::string(kind_name(request.kind)) + " '" + request.query + "'";
        error.json = envelope(request.kind, request.query, {}, truncation, error.code, error.message,
                              request.metadata_version);
        return error;
    }
    return {0, {}, {}, envelope(request.kind, request.query, result, truncation, {}, {},
                                request.metadata_version)};
}

std::string dump_mir(const MirProgram& mir) {
    std::ostringstream out;
    out << "l001-mir-v1 target=" << mir.target_layout_model
        << " file=" << mir.file.value << " document=" << mir.document_hash << '\n';
    for (const auto& function : mir.functions) {
        out << "function " << function.name << " symbol=" << function.symbol.value
            << " result=" << function.result_type.value
            << " origin=" << function.origin.span.start << ':' << function.origin.span.end << '\n';
        for (const auto& block : function.blocks) {
            out << "  block " << block.id.value << " parameters=" << block.parameters.size() << '\n';
            for (const auto& operation : block.operations) {
                out << "    ";
                if (operation.result.value) out << '%' << operation.result.value << " = ";
                out << op_name(operation.kind) << " type=" << operation.type.value;
                if (!operation.arithmetic_op.empty()) out << " op=" << operation.arithmetic_op;
                if (operation.callee.value) out << " callee=" << operation.callee.value;
                if (!operation.inputs.empty()) {
                    out << " inputs=";
                    for (size_t i = 0; i < operation.inputs.size(); ++i) {
                        if (i) out << ',';
                        out << '%' << operation.inputs[i].value;
                    }
                }
                out << " origin=" << operation.origin.span.start << ':'
                    << operation.origin.span.end << '\n';
            }
            out << "    terminator " << term_name(block.terminator.kind);
            if (block.terminator.kind == MirTerminatorKind::Return)
                out << " value=%" << block.terminator.value.value;
            if (block.terminator.kind == MirTerminatorKind::Jump ||
                block.terminator.kind == MirTerminatorKind::Branch)
                out << " true=" << block.terminator.true_target.value;
            if (block.terminator.kind == MirTerminatorKind::Branch)
                out << " false=" << block.terminator.false_target.value;
            out << " origin=" << block.terminator.origin.span.start << ':'
                << block.terminator.origin.span.end << '\n';
        }
    }
    return out.str();
}

} // namespace l001
