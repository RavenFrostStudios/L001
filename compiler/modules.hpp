// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include "lexer.hpp"
#include "parser.hpp"
#include "source.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace l001 {

struct ModuleError : std::runtime_error {
    std::filesystem::path path;
    Span span;
    std::string code;
    std::string message;
    bool has_span = false;

    ModuleError(std::filesystem::path source_path, Span at, std::string error_code,
                std::string detail, size_t line = 1, size_t column = 1, bool located = true)
        : std::runtime_error(source_path.string() + ":" + std::to_string(line) + ":" +
                             std::to_string(column) + ": error [" + error_code + "]: " + detail),
          path(std::move(source_path)), span(at), code(std::move(error_code)),
          message(std::move(detail)), has_span(located) {}
};

struct ModuleDeclaration {
    std::string name;
    CstKind kind;
    bool exported = false;
    size_t node = 0;
};

struct ModuleUnit {
    std::string name;
    std::filesystem::path path;
    std::string source;
    Cst syntax;
    std::vector<std::string> imports;
    std::map<std::string, ModuleDeclaration> declarations;
    uint64_t interface_hash = 0;
};

struct ModuleOrigin {
    size_t begin = 0;
    size_t end = 0;
    std::string module;
    Span original;
};

struct ModuleBundle {
    std::string source;
    std::map<std::string, ModuleUnit> units;
    std::vector<ModuleOrigin> origins;
    std::vector<std::pair<std::string, uint64_t>> interfaces;

    const ModuleOrigin* origin_at(Span span) const {
        auto found = std::upper_bound(origins.begin(), origins.end(), span.start,
            [](size_t start, const ModuleOrigin& origin) { return start < origin.begin; });
        if (found == origins.begin()) return nullptr;
        --found;
        return span.start < found->end ? &*found : nullptr;
    }

    int original_line(Span span, const SourceSnapshot& linked) const {
        const auto* origin = origin_at(span);
        if (!origin) return static_cast<int>(linked.line_column(span.start).line);
        const auto& unit = units.at(origin->module);
        SourceSnapshot snapshot(unit.source, unit.path.string());
        size_t offset = origin->original.start + std::min(span.start - origin->begin,
                                                           origin->original.end - origin->original.start);
        return static_cast<int>(snapshot.line_column(offset).line);
    }

    Span original_span(Span span) const {
        const auto* first = origin_at(span);
        const auto* last = span.end > span.start ? origin_at({span.end - 1, span.end}) : first;
        if (!first || !last || first->module != last->module)
            throw std::logic_error("linked declaration lacks a single module origin");
        return {first->original.start, last->original.end};
    }

    std::string diagnostic(Span span, std::string_view message) const {
        if (const auto* origin = origin_at(span)) {
            const auto& unit = units.at(origin->module);
            SourceSnapshot snapshot(unit.source, unit.path.string());
            size_t delta = std::min(span.start - origin->begin, origin->original.end - origin->original.start);
            auto location = snapshot.line_column(origin->original.start + delta);
            return unit.path.string() + ":" + std::to_string(location.line) + ":" +
                   std::to_string(location.column) + ": error: " + std::string(message);
        }
        return "linked source: error: " + std::string(message);
    }
};

inline uint64_t module_hash(std::string_view text) {
    uint64_t hash = 14695981039346656037ULL;
    for (unsigned char byte : text) { hash ^= byte; hash *= 1099511628211ULL; }
    return hash;
}

inline std::string module_hash_hex(uint64_t hash) {
    std::ostringstream out;
    out << std::hex << std::setfill('0') << std::setw(16) << hash;
    return out.str();
}

inline std::string module_mangle(std::string_view module, std::string_view name) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string result = "l001m_";
    auto append_hex = [&](std::string_view part) {
        for (unsigned char byte : part) {
            result += digits[byte >> 4];
            result += digits[byte & 15];
        }
    };
    append_hex(module);
    result += "_";
    append_hex(name);
    return result;
}

inline std::optional<std::filesystem::path> find_source_root(std::filesystem::path input) {
    for (auto parent = input.parent_path(); !parent.empty(); parent = parent.parent_path()) {
        if (parent.filename() == "src") return parent;
        if (parent == parent.root_path()) break;
    }
    return std::nullopt;
}

class ModuleLoader {
public:
    ModuleLoader(std::filesystem::path root, std::filesystem::path entry,
                 const std::map<std::filesystem::path, std::string>* overrides = nullptr)
        : root_(std::move(root)), entry_(std::move(entry)), overrides_(overrides) {}

    ModuleBundle load() {
        discover_paths();
        entry_source_ = read(entry_);
        entry_name_ = read_module_name(entry_, entry_source_);
        visit(entry_name_, entry_);
        collect_interfaces();
        link();
        return std::move(bundle_);
    }

private:
    std::filesystem::path root_;
    std::filesystem::path entry_;
    ModuleBundle bundle_;
    std::map<std::string, std::filesystem::path> discovered_;
    std::map<std::string, unsigned> state_;
    std::vector<std::string> order_;
    std::string entry_name_;
    std::string entry_source_;
    const std::map<std::filesystem::path, std::string>* overrides_ = nullptr;

    [[noreturn]] void fail(const std::filesystem::path& path, std::string_view source,
                           Span span, std::string_view code, std::string_view message) const {
        size_t line = 1, column = 1;
        for (size_t i = 0; i < std::min(span.start, source.size()); ++i) {
            if (source[i] == '\n') { ++line; column = 1; }
            else ++column;
        }
        throw ModuleError(path, span, std::string(code), std::string(message), line, column);
    }

    std::string read(const std::filesystem::path& path) const {
        if (overrides_) {
            auto found = overrides_->find(path.lexically_normal());
            if (found != overrides_->end()) return found->second;
        }
        std::ifstream stream(path, std::ios::binary);
        if (!stream) throw ModuleError(path, {}, "L001-MOD-001", "missing module file", 1, 1, false);
        return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    }

    void discover_paths() {
        std::vector<std::filesystem::path> paths;
        for (const auto& item : std::filesystem::recursive_directory_iterator(root_))
            if (item.is_regular_file() && item.path().extension() == ".l001")
                paths.push_back(item.path().lexically_normal());
        std::sort(paths.begin(), paths.end(), [](const auto& a, const auto& b) {
            return a.generic_string() < b.generic_string();
        });
        for (const auto& path : paths) {
            std::string relative = path.lexically_relative(root_).generic_string();
            std::string folded = relative;
            for (char& c : folded)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            auto [found, inserted] = discovered_.emplace(folded, path);
            if (!inserted && found->second != path)
                throw ModuleError(path, {}, "L001-MOD-002",
                                  "case-fold path collision with " + found->second.string(), 1, 1, false);
        }
    }

    std::string read_module_name(const std::filesystem::path& path,
                                 const std::string& source) const {
        Cst syntax;
        try {
            SourceSnapshot snapshot(source, path.string());
            syntax = parse_cst(lex(snapshot));
        }
        catch (const Diagnostic& error) {
            fail(path, source, error.span, "L001-MOD-009", error.what());
        }
        if (!syntax.errors.empty()) fail(path, source, syntax.errors.front().span,
                                         syntax.errors.front().code, syntax.errors.front().message);
        for (size_t child : syntax.nodes[syntax.root].children)
            if (syntax.nodes[child].kind == CstKind::Module) return syntax.nodes[child].detail;
        fail(path, source, {0, 0}, "L001-MOD-003", "module declaration is required");
    }

    std::filesystem::path path_for(std::string_view module) const {
        if (module == entry_name_) return entry_;
        std::string relative(module);
        std::replace(relative.begin(), relative.end(), '.', '/');
        return root_ / (relative + ".l001");
    }

    void visit(const std::string& name, const std::filesystem::path& path) {
        if (state_[name] == 1)
            throw ModuleError(path, {}, "L001-MOD-004", "cyclic module import involving " + name,
                              1, 1, false);
        if (state_[name] == 2) return;
        if (!std::filesystem::is_regular_file(path))
            throw ModuleError(path, {}, "L001-MOD-001", "missing module " + name, 1, 1, false);
        state_[name] = 1;
        ModuleUnit unit;
        unit.name = name;
        unit.path = path;
        unit.source = path == entry_ ? entry_source_ : read(path);
        try {
            SourceSnapshot snapshot(unit.source, path.string());
            unit.syntax = parse_cst(lex(snapshot));
        }
        catch (const Diagnostic& error) {
            fail(path, unit.source, error.span, "L001-MOD-009", error.what());
        }
        if (!unit.syntax.errors.empty())
            fail(path, unit.source, unit.syntax.errors.front().span,
                 unit.syntax.errors.front().code, unit.syntax.errors.front().message);
        bool declared = false;
        for (size_t child : unit.syntax.nodes[unit.syntax.root].children) {
            const auto& node = unit.syntax.nodes[child];
            if (node.kind == CstKind::Module) {
                declared = true;
                if (node.detail != name)
                    fail(path, unit.source, node.span, "L001-MOD-003",
                         "module path/declaration mismatch: expected '" + name + "'");
            } else if (node.kind == CstKind::Import) {
                unit.imports.push_back(node.detail);
            } else {
                std::string detail = node.detail;
                bool exported = detail.starts_with("pub ");
                if (exported) detail.erase(0, 4);
                if (detail.starts_with("l001m_"))
                    fail(path, unit.source, node.span, "L001-MOD-005", "reserved linked declaration prefix");
                if (node.kind != CstKind::Function && node.kind != CstKind::ExternFunction &&
                    node.kind != CstKind::Record &&
                    node.kind != CstKind::Enum && node.kind != CstKind::Constant)
                    continue;
                ModuleDeclaration declaration{detail, node.kind, exported, child};
                if (!unit.declarations.emplace(detail, declaration).second)
                    fail(path, unit.source, node.span, "L001-MOD-005", "duplicate declaration '" + detail + "'");
            }
        }
        if (!declared) fail(path, unit.source, {0, 0}, "L001-MOD-003", "module declaration is required");
        if (path.filename() != "main.l001") {
            std::string relative = path.lexically_relative(root_).generic_string();
            relative.resize(relative.size() - 5);
            std::replace(relative.begin(), relative.end(), '/', '.');
            if (relative != name)
                fail(path, unit.source, {0, 0}, "L001-MOD-003", "module path/declaration mismatch");
        } else if (path.parent_path() != root_) {
            std::string relative = path.lexically_relative(root_).generic_string();
            relative.resize(relative.size() - 5);
            std::replace(relative.begin(), relative.end(), '/', '.');
            if (relative != name)
                fail(path, unit.source, {0, 0}, "L001-MOD-003", "module path/declaration mismatch");
        }
        std::sort(unit.imports.begin(), unit.imports.end());
        unit.imports.erase(std::unique(unit.imports.begin(), unit.imports.end()), unit.imports.end());
        std::map<std::string, std::string> folded_imports;
        for (const auto& imported : unit.imports) {
            std::string folded = imported;
            for (char& c : folded)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            auto [found, inserted] = folded_imports.emplace(folded, imported);
            if (!inserted && found->second != imported)
                fail(path, unit.source, {0, 0}, "L001-MOD-002",
                     "case-fold module path collision between '" + found->second + "' and '" + imported + "'");
        }
        bundle_.units.emplace(name, std::move(unit));
        for (const auto& imported : bundle_.units.at(name).imports) {
            if (imported == "std.array" || imported == "std.text" || imported == "std.num" ||
                imported == "std.console" || imported == "std.fs" || imported == "std.process") continue;
            visit(imported, path_for(imported));
        }
        state_[name] = 2;
        order_.push_back(name);
    }

    void collect_interfaces() {
        for (auto& [name, unit] : bundle_.units) {
            std::vector<std::string> signatures;
            const auto& tokens = unit.syntax.lexed.tokens;
            for (const auto& [decl_name, declaration] : unit.declarations) {
                if (!declaration.exported) continue;
                const auto& node = unit.syntax.nodes[declaration.node];
                size_t end = node.token_end;
                if (node.kind == CstKind::Function && !node.children.empty()) {
                    const auto& body = unit.syntax.nodes[node.children.back()];
                    if (body.kind == CstKind::Block) end = body.token_begin;
                }
                for (const auto& type : unit.syntax.nodes) {
                    if (type.kind != CstKind::Type || type.token_begin < node.token_begin ||
                        type.token_end > end) continue;
                    auto private_type = unit.declarations.find(type.detail);
                    if (private_type != unit.declarations.end() &&
                        (private_type->second.kind == CstKind::Record ||
                         private_type->second.kind == CstKind::Enum) &&
                        !private_type->second.exported)
                        fail(unit.path, unit.source, type.span, "L001-MOD-008",
                             "public interface exposes private type '" + type.detail + "'");
                }
                std::string signature = decl_name + ":" + std::to_string(static_cast<int>(node.kind)) + ":";
                for (size_t i = node.token_begin; i < end; ++i) {
                    signature += tokens[i].text;
                    signature += ' ';
                }
                signatures.push_back(std::move(signature));
            }
            std::sort(signatures.begin(), signatures.end());
            std::string canonical = "l001-interface-v1 " + name + "\n";
            for (const auto& signature : signatures) canonical += signature + "\n";
            unit.interface_hash = module_hash(canonical);
            bundle_.interfaces.emplace_back(name, unit.interface_hash);
        }
    }

    struct Replacement { std::string text; bool skip = false; };

    void link() {
        bundle_.source = "module l001_linked;\n";
        std::sort(order_.begin(), order_.end());
        for (const auto& name : order_) {
            const auto& unit = bundle_.units.at(name);
            for (size_t child : unit.syntax.nodes[unit.syntax.root].children) {
                const auto& node = unit.syntax.nodes[child];
                if (node.kind == CstKind::Module || node.kind == CstKind::Import) continue;
                if (node.kind != CstKind::Function && node.kind != CstKind::ExternFunction &&
                    node.kind != CstKind::Record &&
                    node.kind != CstKind::Enum && node.kind != CstKind::Constant) continue;
                append_declaration(unit, node);
            }
        }
    }

    void append_declaration(const ModuleUnit& unit, const CstNode& node) {
        const auto& tokens = unit.syntax.lexed.tokens;
        std::map<size_t, Replacement> replacements;
        auto fail_at = [&](size_t token, std::string_view code, std::string_view message) {
            fail(unit.path, unit.source, tokens[token].span, code, message);
        };
        auto resolve = [&](std::string_view module, std::string_view symbol, size_t token) {
            auto found = bundle_.units.find(std::string(module));
            if (found == bundle_.units.end())
                fail_at(token, "L001-MOD-006", "module '" + std::string(module) + "' is not imported");
            if (module != unit.name &&
                !std::binary_search(unit.imports.begin(), unit.imports.end(), std::string(module)))
                fail_at(token, "L001-MOD-006", "module '" + std::string(module) + "' is not imported");
            auto declaration = found->second.declarations.find(std::string(symbol));
            if (declaration == found->second.declarations.end())
                fail_at(token, "L001-MOD-007", "unknown name '" + std::string(symbol) + "' in module '" +
                        std::string(module) + "'");
            if (module != unit.name && !declaration->second.exported)
                fail_at(token, "L001-MOD-008", "private name '" + std::string(symbol) + "' in module '" +
                        std::string(module) + "'");
            return module_mangle(module, symbol);
        };
        auto replace_range = [&](size_t first, size_t last, std::string value) {
            replacements[first] = {std::move(value), false};
            for (size_t i = first + 1; i < last; ++i) replacements[i] = {{}, true};
        };
        bool entry_main = unit.path == entry_ && unit.declarations.contains("main") &&
                          unit.declarations.at("main").node < unit.syntax.nodes.size();
        size_t declaration_name = node.token_begin +
            (node.kind == CstKind::ExternFunction ? 3 : tokens[node.token_begin].text == "pub" ? 2 : 1);
        std::string original_name = tokens[declaration_name].text;
        replacements[declaration_name] = {node.kind == CstKind::ExternFunction ? original_name :
                                          entry_main && original_name == "main" ? "main" :
                                          module_mangle(unit.name, original_name), false};
        if (tokens[node.token_begin].text == "pub") replacements[node.token_begin] = {{}, true};

        for (const auto& type : unit.syntax.nodes) {
            if (type.kind != CstKind::Type || type.token_begin < node.token_begin ||
                type.token_end > node.token_end) continue;
            size_t first = type.token_begin;
            if (tokens[first].text == "&") { ++first; if (tokens[first].text == "mut") ++first; }
            if (first >= type.token_end) continue;
            std::string spelling = tokens[first].text;
            size_t last = first + 1;
            while (last + 1 < type.token_end && tokens[last].text == ".") {
                spelling += "." + tokens[last + 1].text;
                last += 2;
            }
            if (spelling.find('.') != std::string::npos) {
                size_t dot = spelling.rfind('.');
                replace_range(first, last, resolve(spelling.substr(0, dot), spelling.substr(dot + 1), first));
            } else if (unit.declarations.contains(spelling) &&
                       (unit.declarations.at(spelling).kind == CstKind::Record ||
                        unit.declarations.at(spelling).kind == CstKind::Enum)) {
                replacements[first] = {module_mangle(unit.name, spelling), false};
            }
        }

        for (size_t i = node.token_begin; i < node.token_end; ++i) {
            if (replacements.contains(i) || tokens[i].kind != TokenKind::Identifier ||
                (i > node.token_begin && tokens[i - 1].text == ".")) continue;
            std::string chain = tokens[i].text;
            size_t cursor = i + 1;
            std::vector<std::pair<std::string, size_t>> segments;
            while (cursor + 1 < node.token_end && tokens[cursor].text == "." &&
                   tokens[cursor + 1].kind == TokenKind::Identifier) {
                chain += "." + tokens[cursor + 1].text;
                cursor += 2;
                segments.emplace_back(chain, cursor);
            }
            bool qualified = false;
            for (auto it = segments.rbegin(); it != segments.rend(); ++it) {
                size_t dot = it->first.rfind('.');
                std::string module = it->first.substr(0, dot);
                std::string symbol = it->first.substr(dot + 1);
                std::string relative = module;
                std::replace(relative.begin(), relative.end(), '.', '/');
                relative += ".l001";
                for (char& c : relative)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (!bundle_.units.contains(module) && discovered_.contains(relative))
                    fail_at(i, "L001-MOD-006", "module '" + module + "' is not imported");
                if (bundle_.units.contains(module)) {
                    if (module == unit.name && !bundle_.units.at(module).declarations.contains(symbol))
                        continue;
                    replace_range(i, it->second, resolve(module, symbol, i));
                    qualified = true;
                    break;
                }
            }
            if (qualified) continue;
            auto local = unit.declarations.find(tokens[i].text);
            if (local == unit.declarations.end()) continue;
            bool constructor_or_call = i + 1 < node.token_end &&
                (tokens[i + 1].text == "(" || tokens[i + 1].text == "{" ||
                 (tokens[i + 1].text == "." && local->second.kind == CstKind::Enum));
            if (constructor_or_call || local->second.kind == CstKind::Constant)
                replacements[i] = {local->second.kind == CstKind::ExternFunction ? tokens[i].text :
                                   entry_main && tokens[i].text == "main" ? "main" :
                                   module_mangle(unit.name, tokens[i].text), false};
        }

        for (size_t i = node.token_begin; i < node.token_end; ++i) {
            auto replacement = replacements.find(i);
            if (replacement != replacements.end() && replacement->second.skip) continue;
            std::string token = replacement == replacements.end() ? tokens[i].text : replacement->second.text;
            if (token.empty()) continue;
            size_t begin = bundle_.source.size();
            bundle_.source += token;
            bundle_.origins.push_back({begin, bundle_.source.size(), unit.name, tokens[i].span});
            bundle_.source += ' ';
        }
        bundle_.source += '\n';
    }
};

inline std::optional<ModuleBundle> load_module_bundle(
    const std::filesystem::path& input,
    const std::map<std::filesystem::path, std::string>* overrides = nullptr) {
    auto absolute = std::filesystem::absolute(input).lexically_normal();
    auto root = find_source_root(absolute);
    if (!root) return std::nullopt;
    return ModuleLoader(*root, absolute, overrides).load();
}

} // namespace l001
