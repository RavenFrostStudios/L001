// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "metadata.hpp"
#include "scalar.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace l001 {
namespace {

std::string hex(uint64_t value) { return module_hash_hex(value); }

std::string hash_text(std::string_view domain, std::string_view value) {
    std::string input(domain);
    input += '\0';
    input.append(value);
    return hex(module_hash(input));
}

std::string token_text(const Cst& syntax, size_t begin, size_t end) {
    std::string text;
    for (size_t i = begin; i < end; ++i) {
        if (i != begin) text += ' ';
        text += syntax.lexed.tokens[i].text;
    }
    return text;
}

std::string type_text(const Cst& syntax, size_t id) {
    const auto& node = syntax.nodes.at(id);
    std::string result;
    if (syntax.lexed.tokens[node.token_begin].text == "&") {
        result = "&";
        if (syntax.lexed.tokens[node.token_begin + 1].text == "mut") result += "mut ";
    }
    result += node.detail;
    if (!node.children.empty()) {
        result += '<';
        for (size_t i = 0; i < node.children.size(); ++i) {
            if (i) result += ',';
            result += type_text(syntax, node.children[i]);
        }
        result += '>';
    }
    return result;
}

std::string ownership_of(std::string_view type, const SemanticModel& semantic) {
    if (type.starts_with("&mut ")) return "mutable_borrow";
    if (type.starts_with("&")) return "shared_borrow";
    static const std::set<std::string_view> scalars = {
        "I8", "I16", "I32", "I64", "U8", "U16", "U32", "U64", "USize",
        "F32", "F64", "Bool", "Unit"
    };
    if (scalars.contains(type)) return "copy";
    if (type == "Text" || type.starts_with("Array<")) return "owned";
    if (const auto* record = semantic.record_layout(type)) return record->copy ? "copy" : "owned";
    if (const auto* enumeration = semantic.enum_layout(type))
        return enumeration->copy ? "copy" : "owned";
    return "unknown";
}

std::string call_name(const Cst& syntax, size_t id) {
    const auto& node = syntax.nodes.at(id);
    if (node.kind == CstKind::Name) return node.detail;
    if (node.kind == CstKind::FieldAccess && node.children.size() == 1) {
        std::string base = call_name(syntax, node.children.front());
        if (!base.empty()) return base + "." + node.detail;
    }
    return {};
}

size_t signature_end(const Cst& syntax, const CstNode& node) {
    if (node.kind == CstKind::Constant && node.children.size() == 2)
        return syntax.nodes[node.children.back()].token_begin - 1;
    if (node.kind == CstKind::Function && !node.children.empty()) {
        const auto& last = syntax.nodes[node.children.back()];
        if (last.kind == CstKind::Block) return last.token_begin;
    }
    return node.token_end;
}

void append_json_string(std::ostringstream& out, std::string_view value) {
    static constexpr char digits[] = "0123456789abcdef";
    out << '"';
    for (unsigned char byte : value) {
        if (byte == '"' || byte == '\\') { out << '\\' << static_cast<char>(byte); continue; }
        if (byte == '\n') { out << "\\n"; continue; }
        if (byte == '\r') { out << "\\r"; continue; }
        if (byte == '\t') { out << "\\t"; continue; }
        if (byte < 0x20) {
            out << "\\u00" << digits[byte >> 4] << digits[byte & 15];
            continue;
        }
        out << static_cast<char>(byte);
    }
    out << '"';
}

void append_strings(std::ostringstream& out, const std::vector<std::string>& values) {
    out << '[';
    for (size_t i = 0; i < values.size(); ++i) {
        if (i) out << ',';
        append_json_string(out, values[i]);
    }
    out << ']';
}

std::string constant_text(const ScalarConstant& value) {
    auto scalar = scalar_from_id(value.type);
    if (!scalar) throw std::logic_error("constant metadata requires a checked scalar");
    if (*scalar == ScalarType::Unit) return "unit";
    if (*scalar == ScalarType::Bool) return value.boolean ? "true" : "false";
    if (!floating_type(*scalar)) return signed_integer_type(*scalar)
        ? std::to_string(value.signed_integer) : std::to_string(value.unsigned_integer);
    if (std::isnan(value.floating)) return "nan";
    if (std::isinf(value.floating)) return std::signbit(value.floating) ? "-inf" : "inf";
    char buffer[64];
    auto result = *scalar == ScalarType::F32
        ? std::to_chars(buffer, buffer + sizeof buffer, static_cast<float>(value.floating),
                        std::chars_format::general, std::numeric_limits<float>::max_digits10)
        : std::to_chars(buffer, buffer + sizeof buffer, value.floating,
                        std::chars_format::general, std::numeric_limits<double>::max_digits10);
    if (result.ec != std::errc{}) throw std::logic_error("constant metadata formatting failed");
    return std::string(buffer, result.ptr);
}

std::string constant_interface(const MetadataSummary& item) {
    return hash_text("l001-constant-interface-v2", item.qualified_name + "\n" + item.signature +
        "\n" + item.body_hash.value_or("") + "\n" + item.constant->type + "\n" +
        item.constant->value.value_or("<unchecked>"));
}

void append_summary(std::ostringstream& out, const MetadataSummary& item, int version = 1) {
    out << '{';
    out << "\"kind\":"; append_json_string(out, item.kind);
    out << ",\"qualified_name\":"; append_json_string(out, item.qualified_name);
    out << ",\"symbol_id\":"; append_json_string(out, hex(item.symbol.value));
    out << ",\"file_id\":"; append_json_string(out, hex(item.file.value));
    out << ",\"source_file\":"; append_json_string(out, item.source_file);
    out << ",\"source_span\":{"
        << "\"start\":" << item.source_span.start << ",\"end\":" << item.source_span.end
        << ",\"line\":" << item.start_position.line
        << ",\"column\":" << item.start_position.column
        << ",\"end_line\":" << item.end_position.line
        << ",\"end_column\":" << item.end_position.column << '}';
    out << ",\"document_hash\":"; append_json_string(out, item.document_hash);
    out << ",\"source_hash\":"; append_json_string(out, item.source_hash);
    out << ",\"interface_hash\":"; append_json_string(out, item.interface_hash);
    out << ",\"body_hash\":";
    if (item.body_hash) append_json_string(out, *item.body_hash); else out << "null";
    out << ",\"public\":" << (item.is_public ? "true" : "false");
    out << ",\"signature\":"; append_json_string(out, item.signature);
    out << ",\"parameters\":[";
    for (size_t i = 0; i < item.parameters.size(); ++i) {
        if (i) out << ',';
        out << "{\"name\":"; append_json_string(out, item.parameters[i].name);
        out << ",\"type\":"; append_json_string(out, item.parameters[i].type);
        out << ",\"ownership\":"; append_json_string(out, item.parameters[i].ownership);
        out << '}';
    }
    out << ']';
    out << ",\"return_type\":"; append_json_string(out, item.return_type);
    out << ",\"ownership\":"; append_json_string(out, item.ownership);
    out << ",\"declared_effects\":"; append_strings(out, item.declared_effects);
    out << ",\"inferred_effects\":"; append_strings(out, item.inferred_effects);
    out << ",\"callees\":[";
    for (size_t i = 0; i < item.callees.size(); ++i) {
        if (i) out << ',';
        out << "{\"qualified_name\":"; append_json_string(out, item.callees[i].qualified_name);
        out << ",\"symbol_id\":";
        if (item.callees[i].symbol) append_json_string(out, hex(item.callees[i].symbol->value));
        else out << "null";
        out << '}';
    }
    out << ']';
    out << ",\"referenced_types\":"; append_strings(out, item.referenced_types);
    out << ",\"cost\":{\"local_allocates\":" << (item.local_allocates ? "true" : "false")
        << ",\"local_mutates\":" << (item.local_mutates ? "true" : "false")
        << ",\"transitive\":\"unknown\"}";
    out << ",\"trap\":{\"local_possible\":" << (item.local_traps ? "true" : "false")
        << ",\"transitive\":\"unknown\"}";
    out << ",\"specifications\":{\"preconditions\":";
    append_strings(out, item.specifications.preconditions);
    out << ",\"postconditions\":"; append_strings(out, item.specifications.postconditions);
    out << ",\"invariants\":"; append_strings(out, item.specifications.invariants);
    out << '}';
    out << ",\"status\":{\"check\":"; append_json_string(out, item.check_status);
    out << ",\"test\":"; append_json_string(out, item.test_status);
    out << ",\"proof\":"; append_json_string(out, item.proof_status);
    out << '}';
    if (version == 2) {
        out << ",\"constant\":";
        if (item.constant) {
            out << "{\"type\":"; append_json_string(out, item.constant->type);
            out << ",\"value\":";
            if (item.constant->value) append_json_string(out, *item.constant->value);
            else out << "null";
            out << '}';
        } else out << "null";
    }
    out << '}';
}

} // namespace

SymbolMetadata build_symbol_metadata(const SourceSnapshot& source, const Cst& syntax,
                                     const SemanticModel& semantic, bool checked) {
    if (semantic.document_hash() != SemanticModel::fingerprint(source) ||
        syntax.lexed.tokens.empty() || syntax.lexed.tokens.back().span.start != source.bytes().size())
        throw std::invalid_argument("metadata source, syntax, and HIR must match");
    SymbolMetadata result;
    std::map<SymbolId, std::string> names;
    for (const auto& declaration : semantic.declarations())
        names.emplace(declaration.symbol, declaration.qualified_name);
    for (const auto& declaration : semantic.declarations())
        result.checked_symbol_map.emplace(declaration.symbol,
            std::pair{declaration.qualified_name, declaration.symbol});
    std::vector<std::string> public_interfaces;
    for (const auto& declaration : semantic.declarations()) {
        const auto& node = syntax.nodes.at(semantic.node(declaration.node).origin.syntax_node);
        if (node.kind != CstKind::Function && node.kind != CstKind::ExternFunction &&
            node.kind != CstKind::Record && node.kind != CstKind::Enum &&
            node.kind != CstKind::Constant) continue;
        const auto& hir = semantic.node(declaration.node);
        MetadataSummary item;
        item.kind = node.kind == CstKind::Record ? "record" : node.kind == CstKind::Enum ? "enum" :
                    node.kind == CstKind::ExternFunction ? "extern_function" :
                    node.kind == CstKind::Constant ? "constant" : "function";
        item.qualified_name = declaration.qualified_name;
        item.symbol = declaration.symbol;
        item.file = semantic.file_id();
        item.source_file = source.path();
        item.source_span = node.span;
        item.start_position = source.line_column(node.span.start);
        item.end_position = source.line_column(node.span.end);
        item.document_hash = hex(semantic.document_hash());
        item.source_hash = hash_text("l001-declaration-source-v1",
            std::string_view(source.bytes()).substr(node.span.start, node.span.end - node.span.start));
        item.is_public = node.detail.starts_with("pub ") || node.detail.starts_with("export_c ");
        item.signature = token_text(syntax, node.token_begin, signature_end(syntax, node));
        item.interface_hash = hash_text("l001-symbol-interface-v1",
            semantic.module_name() + "\n" + item.kind + "\n" + item.signature);
        if (item.is_public && node.kind != CstKind::Constant)
            public_interfaces.push_back(item.interface_hash);
        item.declared_effects = hir.declared_effects;
        item.inferred_effects = hir.inferred_effects;
        std::sort(item.declared_effects.begin(), item.declared_effects.end());
        item.declared_effects.erase(
            std::unique(item.declared_effects.begin(), item.declared_effects.end()),
            item.declared_effects.end());
        item.local_allocates = hir.local_allocates;
        item.local_mutates = hir.local_mutates;
        item.local_traps = hir.local_traps;
        item.specifications = hir.specifications;
        item.check_status = checked ? "passed" : "not_run";
        std::set<std::string> types;
        for (size_t i = 0; i < syntax.nodes.size(); ++i) {
            const auto& part = syntax.nodes[i];
            if (part.kind == CstKind::Type && part.span.start >= node.span.start &&
                part.span.end <= node.span.end) types.insert(type_text(syntax, i));
        }
        item.referenced_types.assign(types.begin(), types.end());
        if (node.kind == CstKind::Constant) {
            const auto& initializer = syntax.nodes.at(node.children.at(1));
            item.body_hash = hash_text("l001-constant-body-v1",
                token_text(syntax, initializer.token_begin, initializer.token_end));
            item.constant = MetadataConstant{type_text(syntax, node.children.at(0)), std::nullopt};
            if (auto value = semantic.constant_value(declaration.symbol))
                item.constant->value = constant_text(*value);
            item.ownership = "copy";
            item.interface_hash = constant_interface(item);
            result.constants.push_back(std::move(item));
        } else if (node.kind == CstKind::Function || node.kind == CstKind::ExternFunction) {
            for (size_t child : node.children) {
                const auto& part = syntax.nodes[child];
                if (part.kind == CstKind::Parameter && !part.children.empty()) {
                    std::string type = type_text(syntax, part.children.front());
                    item.parameters.push_back({part.detail, type, ownership_of(type, semantic)});
                } else if (part.kind == CstKind::Type) {
                    item.return_type = type_text(syntax, child);
                }
            }
            item.ownership = ownership_of(item.return_type, semantic);
            if (node.kind == CstKind::Function && !node.children.empty()) {
                const auto& body = syntax.nodes[node.children.back()];
                if (body.kind == CstKind::Block) {
                    item.body_hash = hash_text("l001-symbol-body-v1",
                        token_text(syntax, body.token_begin, body.token_end));
                    std::set<std::pair<std::string, uint64_t>> unique;
                    for (size_t i = 0; i < syntax.nodes.size(); ++i) {
                        const auto& call = syntax.nodes[i];
                        if (call.kind != CstKind::Call || call.children.empty() ||
                            call.span.start < body.span.start || call.span.end > body.span.end) continue;
                        std::string name = call_name(syntax, call.children.front());
                        const auto& call_hir = semantic.nodes()[i];
                        std::optional<SymbolId> symbol = call_hir.resolved_symbol;
                        if (symbol) {
                            auto found = names.find(*symbol);
                            if (found != names.end()) name = found->second;
                        }
                        if (!name.empty() && unique.emplace(name, symbol ? symbol->value : 0).second)
                            item.callees.push_back({name, symbol});
                    }
                }
            }
            result.functions.push_back(std::move(item));
        } else {
            item.ownership = node.kind == CstKind::Record
                ? (semantic.record_layout(node.detail.starts_with("pub ") ? node.detail.substr(4) : node.detail)->copy
                    ? "copy" : "owned")
                : (semantic.enum_layout(node.detail.starts_with("pub ") ? node.detail.substr(4) : node.detail)->copy
                    ? "copy" : "owned");
            result.types.push_back(std::move(item));
        }
    }
    std::sort(public_interfaces.begin(), public_interfaces.end());
    std::string canonical = "l001-interface-summary-v1 " + semantic.module_name() + "\n";
    for (const auto& hash : public_interfaces) canonical += hash + "\n";
    result.module_interfaces.emplace_back(semantic.module_name(), hex(module_hash(canonical)));
    return result;
}

SymbolMetadata build_project_metadata(const ModuleBundle& bundle,
                                      const std::filesystem::path& entry,
                                      const SourceSnapshot& linked_source,
                                      const Cst& linked_syntax,
                                      const SemanticModel& linked_semantic) {
    auto linked = build_symbol_metadata(linked_source, linked_syntax, linked_semantic, true);
    std::map<std::string, const MetadataSummary*> linked_functions, linked_types, linked_constants;
    for (const auto& item : linked.functions) linked_functions.emplace(item.qualified_name, &item);
    for (const auto& item : linked.types) linked_types.emplace(item.qualified_name, &item);
    for (const auto& item : linked.constants) linked_constants.emplace(item.qualified_name, &item);
    std::map<SymbolId, std::pair<std::string, SymbolId>> symbol_map;
    SymbolMetadata result;
    for (const auto& [module, hash] : bundle.interfaces)
        result.module_interfaces.emplace_back(module, hex(hash));
    auto absolute_entry = std::filesystem::absolute(entry).lexically_normal();
    for (const auto& [module, unit] : bundle.units) {
        SourceSnapshot source(unit.source, unit.path.string());
        auto semantic = SemanticModel::build(source, unit.syntax);
        auto original = build_symbol_metadata(source, unit.syntax, semantic, true);
        auto linked_name = [&](const MetadataSummary& item) {
            std::string bare = item.qualified_name.substr(module.size() + 1);
            bool entry_main = item.kind == "function" &&
                              unit.path.lexically_normal() == absolute_entry && bare == "main";
            bool export_c = item.kind == "function" &&
                            unit.declarations.contains(bare) && unit.declarations.at(bare).exported_c;
            return "l001_linked." + ((item.kind == "extern_function" || export_c) ? bare :
                                      entry_main ? "main" : module_mangle(module, bare));
        };
        for (auto& item : original.functions) {
            auto found = linked_functions.find(linked_name(item));
            if (found == linked_functions.end())
                throw std::logic_error("checked function lacks linked metadata: " + item.qualified_name);
            const auto& checked = *found->second;
            symbol_map.emplace(checked.symbol, std::pair{item.qualified_name, item.symbol});
            item.inferred_effects = checked.inferred_effects;
            item.local_allocates = checked.local_allocates;
            item.local_mutates = checked.local_mutates;
            item.local_traps = checked.local_traps;
            item.callees = checked.callees;
            for (size_t i = 0; i < item.parameters.size() && i < checked.parameters.size(); ++i)
                item.parameters[i].ownership = checked.parameters[i].ownership;
            item.ownership = checked.ownership;
            result.functions.push_back(std::move(item));
        }
        for (auto& item : original.types) {
            auto found = linked_types.find(linked_name(item));
            if (found == linked_types.end())
                throw std::logic_error("checked type lacks linked metadata: " + item.qualified_name);
            item.ownership = found->second->ownership;
            result.types.push_back(std::move(item));
        }
        for (auto& item : original.constants) {
            auto found = linked_constants.find(linked_name(item));
            if (found == linked_constants.end() || !found->second->constant ||
                !found->second->constant->value)
                throw std::logic_error("checked constant lacks linked value: " + item.qualified_name);
            item.constant = found->second->constant;
            item.interface_hash = constant_interface(item);
            symbol_map.emplace(found->second->symbol, std::pair{item.qualified_name, item.symbol});
            result.constants.push_back(std::move(item));
        }
    }
    for (auto& item : result.functions) {
        for (auto& callee : item.callees) {
            if (!callee.symbol) continue;
            auto found = symbol_map.find(*callee.symbol);
            if (found == symbol_map.end())
                throw std::logic_error("linked callee lacks original declaration: " + callee.qualified_name);
            callee.qualified_name = found->second.first;
            callee.symbol = found->second.second;
        }
    }
    result.checked_symbol_map = std::move(symbol_map);
    auto order = [](const MetadataSummary& a, const MetadataSummary& b) {
        return a.qualified_name < b.qualified_name;
    };
    std::sort(result.functions.begin(), result.functions.end(), order);
    std::sort(result.types.begin(), result.types.end(), order);
    std::sort(result.constants.begin(), result.constants.end(), order);
    return result;
}

std::string SymbolMetadata::to_json(int version) const {
    if (version != 1 && version != 2) throw std::invalid_argument("unsupported metadata version");
    std::ostringstream out;
    out << "{\"schema_version\":" << version << ",\"module_interfaces\":[";
    for (size_t i = 0; i < module_interfaces.size(); ++i) {
        if (i) out << ',';
        out << "{\"module\":"; append_json_string(out, module_interfaces[i].first);
        std::string interface_hash = module_interfaces[i].second;
        if (version == 2) {
            std::vector<std::string> hashes;
            for (const auto* values : {&functions, &types, &constants})
                for (const auto& item : *values)
                    if (item.is_public && item.qualified_name.substr(0, item.qualified_name.rfind('.')) ==
                        module_interfaces[i].first) hashes.push_back(item.interface_hash);
            std::sort(hashes.begin(), hashes.end());
            std::string canonical = "l001-interface-summary-v2 " + module_interfaces[i].first + "\n";
            for (const auto& hash : hashes) canonical += hash + "\n";
            interface_hash = hex(module_hash(canonical));
        }
        out << ",\"interface_hash\":"; append_json_string(out, interface_hash);
        out << '}';
    }
    out << "],\"functions\":[";
    for (size_t i = 0; i < functions.size(); ++i) {
        if (i) out << ',';
        append_summary(out, functions[i], version);
    }
    out << "],\"types\":[";
    for (size_t i = 0; i < types.size(); ++i) {
        if (i) out << ',';
        append_summary(out, types[i], version);
    }
    if (version == 2) {
        out << "],\"constants\":[";
        for (size_t i = 0; i < constants.size(); ++i) {
            if (i) out << ',';
            append_summary(out, constants[i], version);
        }
    }
    out << "]}\n";
    return out.str();
}

std::string metadata_summary_json(const MetadataSummary& item, int version) {
    std::ostringstream out;
    append_summary(out, item, version);
    return out.str();
}

} // namespace l001
