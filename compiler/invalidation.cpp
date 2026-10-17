// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "invalidation.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vector>
#endif

namespace l001 {
namespace {

void append_part(std::string& text, std::string_view part) {
    text += std::to_string(part.size());
    text += ':';
    text.append(part);
}

std::string module_body_hash(const ModuleUnit& unit) {
    std::string body;
    for (size_t id : unit.syntax.nodes[unit.syntax.root].children) {
        const auto& declaration = unit.syntax.nodes[id];
        if (declaration.kind == CstKind::Function && !declaration.children.empty()) {
            const auto& block = unit.syntax.nodes[declaration.children.back()];
            if (block.kind != CstKind::Block) continue;
            append_part(body, declaration.detail);
            for (size_t i = block.token_begin; i < block.token_end; ++i)
                append_part(body, unit.syntax.lexed.tokens[i].text);
        } else if (declaration.kind == CstKind::Constant) {
            append_part(body, declaration.detail);
            for (size_t i = declaration.token_begin; i < declaration.token_end; ++i)
                append_part(body, unit.syntax.lexed.tokens[i].text);
        }
    }
    return cache_hash("l001-module-body-v1", body);
}

bool hex_hash(std::string_view value) {
    return value.size() == 16 &&
        std::all_of(value.begin(), value.end(), [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        });
}

} // namespace

std::string cache_hash(std::string_view domain, std::string_view data) {
    std::string input;
    append_part(input, domain);
    append_part(input, data);
    return module_hash_hex(module_hash(input));
}

std::string compiler_binary_hash() {
    static const std::string value = [] {
#ifdef _WIN32
        std::vector<wchar_t> path(256);
        for (;;) {
            DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
            if (!length) throw std::runtime_error("cannot locate running compiler");
            if (length < path.size()) { path.resize(length); break; }
            if (path.size() >= 32768) throw std::runtime_error("running compiler path is too long");
            path.resize(std::min<size_t>(path.size() * 2, 32768));
        }
        std::ifstream file(std::filesystem::path(std::wstring(path.begin(), path.end())), std::ios::binary);
#else
        std::ifstream file("/proc/self/exe", std::ios::binary);
#endif
        if (!file) throw std::runtime_error("cannot hash running compiler");
        uint64_t hash = 14695981039346656037ULL;
        char bytes[8192];
        while (file) {
            file.read(bytes, sizeof(bytes));
            for (std::streamsize i = 0; i < file.gcount(); ++i) {
                hash ^= static_cast<unsigned char>(bytes[i]);
                hash *= 1099511628211ULL;
            }
        }
        if (!file.eof()) throw std::runtime_error("cannot read running compiler for hash");
        return module_hash_hex(hash);
    }();
    return value;
}

std::string runtime_cache_epoch() {
    std::string value = "l001-c17-runtime-v1";
    if (const char* override = std::getenv("L001_CACHE_RUNTIME_EPOCH")) {
        if (std::char_traits<char>::length(override) > 128)
            throw std::runtime_error("L001_CACHE_RUNTIME_EPOCH exceeds 128 bytes");
        value += ':';
        value += override;
    }
    return value;
}

InvalidationState capture_invalidation_state(const ModuleBundle& bundle,
                                             std::string_view context) {
    InvalidationState state;
    state.context_hash = cache_hash("l001-cache-context-v1", context);
    std::string key;
    append_part(key, state.context_hash);
    for (const auto& [name, unit] : bundle.units) {
        ModuleCacheStamp stamp;
        stamp.source_hash = cache_hash("l001-module-source-v1", unit.source);
        stamp.interface_hash = module_hash_hex(unit.interface_hash);
        stamp.body_hash = module_body_hash(unit);
        stamp.imports = unit.imports;
        append_part(key, name);
        append_part(key, stamp.source_hash);
        append_part(key, stamp.interface_hash);
        append_part(key, stamp.body_hash);
        for (const auto& imported : stamp.imports) append_part(key, imported);
        state.modules.emplace(name, std::move(stamp));
    }
    state.key = cache_hash("l001-cache-key-v1", key);
    return state;
}

InvalidationResult compare_invalidation(const std::optional<InvalidationState>& previous,
                                        const InvalidationState& current) {
    InvalidationResult result;
    result.context_changed = !previous || previous->context_hash != current.context_hash;
    if (!previous) {
        for (const auto& [name, stamp] : current.modules) {
            (void)stamp;
            result.changed.insert(name);
            result.interface_changed.insert(name);
            result.body_changed.insert(name);
            result.invalidated.insert(name);
        }
        return result;
    }
    for (const auto& [name, stamp] : current.modules) {
        auto old = previous->modules.find(name);
        if (old == previous->modules.end() || old->second.source_hash != stamp.source_hash ||
            old->second.imports != stamp.imports)
            result.changed.insert(name);
        if (old == previous->modules.end() || old->second.interface_hash != stamp.interface_hash)
            result.interface_changed.insert(name);
        if (old == previous->modules.end() || old->second.body_hash != stamp.body_hash)
            result.body_changed.insert(name);
    }
    for (const auto& [name, stamp] : previous->modules) {
        (void)stamp;
        if (!current.modules.contains(name)) {
            result.changed.insert(name);
            result.interface_changed.insert(name);
            result.body_changed.insert(name);
        }
    }
    result.invalidated = result.changed;
    // Context changes force rechecking without inventing textual interface edits.
    if (result.context_changed)
        for (const auto& [name, stamp] : current.modules) {
            (void)stamp;
            result.invalidated.insert(name);
        }
    std::map<std::string, std::set<std::string>> dependents;
    auto add_edges = [&](const auto& modules) {
        for (const auto& [name, stamp] : modules)
            for (const auto& imported : stamp.imports) dependents[imported].insert(name);
    };
    add_edges(previous->modules);
    add_edges(current.modules);
    std::vector<std::string> pending(result.interface_changed.begin(), result.interface_changed.end());
    std::set<std::string> visited(result.interface_changed.begin(), result.interface_changed.end());
    while (!pending.empty()) {
        std::string name = pending.back(); pending.pop_back();
        for (const auto& dependent : dependents[name]) {
            if (current.modules.contains(dependent)) result.invalidated.insert(dependent);
            if (visited.insert(dependent).second) pending.push_back(dependent);
        }
    }
    return result;
}

std::string serialize_invalidation_state(const InvalidationState& state) {
    std::ostringstream out;
    out << "l001-cache-v1 " << state.context_hash << ' ' << state.key << ' '
        << state.modules.size() << '\n';
    for (const auto& [name, stamp] : state.modules) {
        out << name << ' ' << stamp.source_hash << ' ' << stamp.interface_hash << ' '
            << stamp.body_hash << ' ' << stamp.imports.size();
        for (const auto& imported : stamp.imports) out << ' ' << imported;
        out << '\n';
    }
    return out.str();
}

std::optional<InvalidationState> parse_invalidation_state(std::string_view text) {
    std::istringstream input{std::string(text)};
    std::string version;
    InvalidationState state;
    size_t count = 0;
    if (!(input >> version >> state.context_hash >> state.key >> count) ||
        version != "l001-cache-v1" || !hex_hash(state.context_hash) ||
        !hex_hash(state.key) || count > 4096) return std::nullopt;
    for (size_t i = 0; i < count; ++i) {
        std::string name;
        ModuleCacheStamp stamp;
        size_t imports = 0;
        if (!(input >> name >> stamp.source_hash >> stamp.interface_hash >> stamp.body_hash >> imports) ||
            !hex_hash(stamp.source_hash) || !hex_hash(stamp.interface_hash) ||
            !hex_hash(stamp.body_hash) || imports > 4096) return std::nullopt;
        for (size_t j = 0; j < imports; ++j) {
            std::string imported;
            if (!(input >> imported)) return std::nullopt;
            stamp.imports.push_back(std::move(imported));
        }
        if (!state.modules.emplace(std::move(name), std::move(stamp)).second)
            return std::nullopt;
    }
    std::string trailing;
    if (input >> trailing) return std::nullopt;
    return state;
}

} // namespace l001
