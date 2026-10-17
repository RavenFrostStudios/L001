// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "manifest.hpp"
#include "source.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <string_view>

namespace l001 {
namespace {

struct Value {
    enum class Kind { String, Array, InlineTable } kind;
    std::string text;
    std::vector<std::string> array;
    std::map<std::string, std::string> fields;
};

using Table = std::map<std::string, Value>;
using Document = std::map<std::string, Table>;

[[noreturn]] void config_error(std::string_view code, const std::string& message) {
    throw ManifestError("L001-CONFIG-" + std::string(code) + ": " + message);
}

std::string read_file(const std::filesystem::path& path, size_t limit = 8 * 1024 * 1024) {
    std::error_code error;
    auto size = std::filesystem::file_size(path, error);
    if (error || size > limit)
        config_error("001", "missing, unreadable, or oversized file '" + path.string() + "'");
    std::ifstream stream(path, std::ios::binary);
    if (!stream) config_error("001", "cannot read file '" + path.string() + "'");
    std::string bytes(std::istreambuf_iterator<char>(stream), {});
    if (bytes.size() > limit) config_error("001", "file exceeds size limit: '" + path.string() + "'");
    return bytes;
}

void append_utf8(std::string& out, uint32_t codepoint) {
    if (codepoint > 0x10ffff || (codepoint >= 0xd800 && codepoint <= 0xdfff))
        config_error("002", "invalid Unicode escape in manifest");
    if (codepoint < 0x80) out.push_back(static_cast<char>(codepoint));
    else if (codepoint < 0x800) {
        out.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else if (codepoint < 0x10000) {
        out.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else {
        out.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    }
}

class TomlParser {
public:
    TomlParser(std::string bytes, std::filesystem::path path)
        : bytes_(std::move(bytes)), path_(std::move(path)) {
        try { SourceSnapshot valid(bytes_, path_.string()); (void)valid; }
        catch (const Diagnostic& error) {
            config_error("002", "invalid UTF-8 in '" + path_.string() +
                          "' at byte " + std::to_string(error.span.start));
        }
    }

    Document parse() {
        Document result;
        std::string table;
        while (true) {
            horizontal();
            if (at('#')) comment();
            if (newline()) continue;
            if (end()) break;
            if (take('[')) {
                std::string next = key();
                while (take('.')) next += "." + key();
                need(']');
                finish_line();
                if (!seen_tables_.insert(next).second) fail("duplicate table '" + next + "'");
                table = std::move(next);
                result[table];
            } else {
                if (table.empty()) fail("keys must appear inside a table");
                std::string name = key();
                horizontal(); need('='); horizontal();
                Value value = parse_value();
                finish_line();
                if (!result[table].emplace(name, std::move(value)).second)
                    fail("duplicate key '" + name + "' in table '" + table + "'");
            }
        }
        return result;
    }

private:
    std::string bytes_;
    std::filesystem::path path_;
    size_t pos_ = 0;
    std::set<std::string> seen_tables_;

    bool end() const { return pos_ == bytes_.size(); }
    bool at(char c) const { return !end() && bytes_[pos_] == c; }
    bool take(char c) { if (!at(c)) return false; ++pos_; return true; }
    void need(char c) { if (!take(c)) fail(std::string("expected '") + c + "'"); }
    [[noreturn]] void fail(const std::string& message) const {
        size_t line = 1, column = 1;
        for (size_t i = 0; i < pos_; ++i) {
            if (bytes_[i] == '\n') { ++line; column = 1; }
            else ++column;
        }
        config_error("002", path_.string() + ":" + std::to_string(line) + ":" +
                      std::to_string(column) + ": " + message);
    }
    void horizontal() { while (at(' ') || at('\t')) ++pos_; }
    bool newline() {
        if (take('\n')) return true;
        if (take('\r')) { need('\n'); return true; }
        return false;
    }
    void comment() {
        need('#');
        while (!end() && !at('\n') && !at('\r')) ++pos_;
    }
    void finish_line() {
        horizontal();
        if (at('#')) comment();
        if (!newline() && !end()) fail("expected end of line");
    }
    void array_space() {
        while (true) {
            horizontal();
            if (at('#')) comment();
            if (!newline()) break;
        }
        horizontal();
    }
    std::string key() {
        horizontal();
        if (at('"') || at('\'')) return string();
        size_t begin = pos_;
        while (!end()) {
            unsigned char c = static_cast<unsigned char>(bytes_[pos_]);
            if (!std::isalnum(c) && c != '_' && c != '-') break;
            ++pos_;
        }
        if (begin == pos_) fail("expected key");
        return bytes_.substr(begin, pos_ - begin);
    }
    uint32_t unicode_escape(size_t digits) {
        uint32_t codepoint = 0;
        for (size_t i = 0; i < digits; ++i) {
            if (end()) fail("truncated Unicode escape");
            char digit = bytes_[pos_++];
            codepoint <<= 4;
            if (digit >= '0' && digit <= '9') codepoint |= digit - '0';
            else if (digit >= 'a' && digit <= 'f') codepoint |= digit - 'a' + 10;
            else if (digit >= 'A' && digit <= 'F') codepoint |= digit - 'A' + 10;
            else fail("invalid Unicode escape");
        }
        return codepoint;
    }
    std::string string() {
        if (end()) fail("expected string");
        char quote = bytes_[pos_++];
        std::string result;
        while (!end()) {
            unsigned char c = static_cast<unsigned char>(bytes_[pos_++]);
            if (c == static_cast<unsigned char>(quote)) return result;
            if (c < 0x20 || c == 0x7f) fail("control character in string");
            if (quote == '"' && c == '\\') {
                if (end()) fail("truncated string escape");
                char escape = bytes_[pos_++];
                switch (escape) {
                case 'b': result.push_back('\b'); break;
                case 't': result.push_back('\t'); break;
                case 'n': result.push_back('\n'); break;
                case 'f': result.push_back('\f'); break;
                case 'r': result.push_back('\r'); break;
                case '"': result.push_back('"'); break;
                case '\\': result.push_back('\\'); break;
                case 'u': append_utf8(result, unicode_escape(4)); break;
                case 'U': append_utf8(result, unicode_escape(8)); break;
                default: fail("unsupported string escape");
                }
            } else result.push_back(static_cast<char>(c));
        }
        fail("unterminated string");
    }
    Value parse_value() {
        if (at('"') || at('\'')) return {Value::Kind::String, string(), {}, {}};
        if (take('[')) {
            Value value{Value::Kind::Array, {}, {}, {}};
            array_space();
            while (!take(']')) {
                if (!at('"') && !at('\'')) fail("array entries must be strings");
                value.array.push_back(string());
                array_space();
                if (take(']')) return value;
                need(','); array_space();
            }
            return value;
        }
        if (take('{')) {
            Value value{Value::Kind::InlineTable, {}, {}, {}};
            horizontal();
            while (!take('}')) {
                std::string name = key();
                horizontal(); need('='); horizontal();
                if (!at('"') && !at('\'')) fail("inline table values must be strings");
                if (!value.fields.emplace(name, string()).second)
                    fail("duplicate inline table key '" + name + "'");
                horizontal();
                if (take('}')) return value;
                need(','); horizontal();
            }
            return value;
        }
        fail("unsupported TOML value (expected a string, string array, or local path table)");
    }
};

void require_keys(const Table& table, std::initializer_list<std::string_view> allowed,
                  const std::string& name) {
    for (const auto& [key, value] : table) {
        (void)value;
        if (std::find(allowed.begin(), allowed.end(), key) == allowed.end())
            config_error("003", "unsupported key '" + name + "." + key + "'");
    }
}

std::string get_string(const Table& table, const std::string& key,
                       std::string fallback = {}) {
    auto found = table.find(key);
    if (found == table.end()) return fallback;
    if (found->second.kind != Value::Kind::String)
        config_error("003", "'" + key + "' must be a string");
    return found->second.text;
}

std::vector<std::string> get_array(const Table& table, const std::string& key) {
    auto found = table.find(key);
    if (found == table.end()) return {};
    if (found->second.kind != Value::Kind::Array)
        config_error("003", "'" + key + "' must be a string array");
    return found->second.array;
}

void require_name(const std::string& name, std::string_view field) {
    if (name.empty() || !std::isalpha(static_cast<unsigned char>(name.front())) ||
        !std::all_of(name.begin() + 1, name.end(), [](unsigned char c) {
            return std::isalnum(c) || c == '_' || c == '-';
        })) config_error("003", "invalid " + std::string(field) + " '" + name + "'");
}

bool network_path(std::string_view value) {
    return value.starts_with("https://") || value.starts_with("http://") ||
           value.starts_with("git+") || value.starts_with("ssh://") ||
           value.starts_with("git@");
}

std::filesystem::path canonical_existing(const std::filesystem::path& base,
                                          const std::string& value, bool directory) {
    if (value.empty() || network_path(value))
        config_error("004", "network or empty path is not a local input: '" + value + "'");
    if (std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 0x20 || c == 0x7f; }))
        config_error("004", "control byte in local path");
    std::filesystem::path relative(value);
    if (relative.is_absolute()) config_error("004", "absolute path is not allowed: '" + value + "'");
    std::error_code error;
    auto path = std::filesystem::canonical(base / relative, error);
    if (error || (directory ? !std::filesystem::is_directory(path) : !std::filesystem::is_regular_file(path)))
        config_error("004", "missing or wrong-kind local path: '" + value + "'");
    return path;
}

bool within(const std::filesystem::path& path, const std::filesystem::path& root) {
    auto p = path.begin(), r = root.begin();
    for (; r != root.end(); ++r, ++p) if (p == path.end() || *p != *r) return false;
    return true;
}

constexpr uint64_t basis = 14695981039346656037ULL;
constexpr uint64_t prime = 1099511628211ULL;

void hash_bytes(uint64_t& hash, std::string_view bytes) {
    uint64_t size = bytes.size();
    for (int i = 0; i < 8; ++i) { hash ^= size & 0xff; hash *= prime; size >>= 8; }
    for (unsigned char byte : bytes) { hash ^= byte; hash *= prime; }
}

std::string hex(uint64_t hash) {
    std::ostringstream out;
    out << std::hex << std::setfill('0') << std::setw(16) << hash;
    return out.str();
}

std::string file_hash(const std::filesystem::path& path) {
    uint64_t hash = basis;
    hash_bytes(hash, read_file(path));
    return hex(hash);
}

std::string tree_hash(const std::filesystem::path& root) {
    std::vector<std::filesystem::path> paths;
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator it(root, error), end; it != end; it.increment(error)) {
        if (error) config_error("005", "cannot inspect local dependency '" + root.string() + "'");
        const auto& path = it->path();
        auto relative = path.lexically_relative(root);
        if (it->is_symlink()) config_error("005", "symlink in local dependency: '" + path.string() + "'");
        if (it->is_directory()) {
            if (path.filename() == ".git" || path.filename() == "build")
                it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file()) config_error("005", "unsupported dependency input: '" + path.string() + "'");
        if (relative == "l001.lock") continue;
        paths.push_back(relative);
        if (paths.size() > 10000) config_error("005", "too many local dependency files");
    }
    if (error) config_error("005", "cannot inspect local dependency '" + root.string() + "'");
    std::sort(paths.begin(), paths.end());
    uint64_t hash = basis;
    for (const auto& relative : paths) {
        hash_bytes(hash, relative.generic_string());
        hash_bytes(hash, read_file(root / relative));
    }
    return hex(hash);
}

std::string toml_quote(std::string_view value) {
    std::string out = "\"";
    for (char c : value) {
        if (c == '"' || c == '\\') { out.push_back('\\'); out.push_back(c); }
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out.push_back(c);
    }
    return out + '"';
}

std::string display_path(const std::filesystem::path& path, const std::filesystem::path& root) {
    if (within(path, root)) return path.lexically_relative(root).generic_string();
    return path.generic_string();
}

class Resolver {
public:
    ResolvedManifest resolve(const std::filesystem::path& path) {
        std::error_code error;
        auto manifest_path = std::filesystem::canonical(path, error);
        if (error || !std::filesystem::is_regular_file(manifest_path))
            config_error("001", "missing l001.toml: '" + path.string() + "'");
        if (manifest_path.filename() != "l001.toml")
            config_error("001", "expected l001.toml: '" + manifest_path.string() + "'");
        if (auto found = resolved_.find(manifest_path); found != resolved_.end())
            return *found->second;
        if (active_.size() + resolved_.size() >= 128)
            config_error("006", "too many local packages or dependency depth (limit 128)");
        if (!active_.insert(manifest_path).second)
            config_error("006", "cyclic local dependency at '" + manifest_path.string() + "'");
        try {
            auto result = resolve_one(manifest_path);
            resolved_.emplace(manifest_path, std::make_shared<const ResolvedManifest>(result));
            active_.erase(manifest_path);
            return result;
        } catch (...) {
            active_.erase(manifest_path);
            throw;
        }
    }

private:
    std::set<std::filesystem::path> active_;
    std::map<std::filesystem::path, std::shared_ptr<const ResolvedManifest>> resolved_;

    ResolvedManifest resolve_one(const std::filesystem::path& manifest_path) {
        std::string bytes = read_file(manifest_path, 1024 * 1024);
        Document doc = TomlParser(std::move(bytes), manifest_path).parse();
        for (const auto& [table, values] : doc) {
            (void)values;
            if (table != "project" && table != "build" && table != "native" &&
                table != "dependencies" && !table.starts_with("dependencies."))
                config_error("003", "unsupported table '" + table + "'");
        }
        if (!doc.contains("project")) config_error("003", "missing [project] table");
        auto root = manifest_path.parent_path();
        const Table empty;
        const auto& project = doc.at("project");
        auto build_it = doc.find("build");
        auto native_it = doc.find("native");
        auto dep_it = doc.find("dependencies");
        const Table& build = build_it == doc.end() ? empty : build_it->second;
        const Table& native = native_it == doc.end() ? empty : native_it->second;
        const Table& dependency_table = dep_it == doc.end() ? empty : dep_it->second;
        require_keys(project, {"name", "language", "entry"}, "project");
        require_keys(build, {"target", "profile"}, "build");
        require_keys(native, {"sources", "include_dirs", "libraries", "external_roots"}, "native");
        ResolvedManifest result;
        result.root = root;
        result.name = get_string(project, "name");
        result.language = get_string(project, "language");
        result.target = get_string(build, "target", "host");
        result.profile = get_string(build, "profile", "debug");
        require_name(result.name, "project name");
        if (result.language != "0.1") config_error("003", "unsupported language version '" + result.language + "'");
        if (result.target != "host") config_error("003", "unsupported build target '" + result.target + "'");
        if (result.profile != "debug" && result.profile != "release")
            config_error("003", "unsupported build profile '" + result.profile + "'");
        result.entry = canonical_existing(root, get_string(project, "entry"), false);
        if (!within(result.entry, root)) config_error("004", "entry is outside project root");
        if (result.entry.extension() != ".l001") config_error("003", "entry must be an .l001 source");
        result.entry_hash = file_hash(result.entry);

        std::map<std::string, std::string> dependencies;
        for (const auto& [name, value] : dependency_table) {
            require_name(name, "dependency name");
            if (value.kind != Value::Kind::InlineTable || value.fields.size() != 1 ||
                !value.fields.contains("path"))
                config_error("003", "dependency '" + name + "' requires only a local path");
            dependencies.emplace(name, value.fields.at("path"));
        }
        for (const auto& [table, values] : doc) {
            if (!table.starts_with("dependencies.")) continue;
            std::string name = table.substr(std::string("dependencies.").size());
            require_name(name, "dependency name");
            require_keys(values, {"path"}, table);
            if (dependencies.contains(name)) config_error("003", "duplicate dependency '" + name + "'");
            dependencies.emplace(name, get_string(values, "path"));
        }
        for (const auto& [name, value] : dependencies) {
            auto dep_root = canonical_existing(root, value, true);
            auto child = resolve(dep_root / "l001.toml");
            if (child.name != name)
                config_error("003", "dependency '" + name + "' declares project '" + child.name + "'");
            uint64_t hash = basis;
            hash_bytes(hash, tree_hash(dep_root));
            hash_bytes(hash, child.lock_data());
            result.dependencies.push_back({name, dep_root.lexically_relative(root).generic_string(), hex(hash)});
            result.dependency_manifests.push_back(std::make_shared<const ResolvedManifest>(std::move(child)));
        }

        std::vector<std::filesystem::path> external_roots;
        for (const auto& value : get_array(native, "external_roots")) {
            auto external = canonical_existing(root, value, true);
            external_roots.push_back(external);
            result.native_external_roots.push_back(display_path(external, root));
        }
        std::sort(external_roots.begin(), external_roots.end());
        external_roots.erase(std::unique(external_roots.begin(), external_roots.end()), external_roots.end());
        std::sort(result.native_external_roots.begin(), result.native_external_roots.end());
        result.native_external_roots.erase(
            std::unique(result.native_external_roots.begin(), result.native_external_roots.end()),
            result.native_external_roots.end());
        auto native_path = [&](const std::string& value, bool directory) {
            auto path = canonical_existing(root, value, directory);
            bool allowed = within(path, root);
            for (const auto& external : external_roots) allowed |= within(path, external);
            if (!allowed) config_error("004", "native path outside configured roots: '" + value + "'");
            return path;
        };
        for (const auto& value : get_array(native, "sources")) {
            auto path = native_path(value, false);
            if (path.extension() != ".c") config_error("003", "native source must be a .c file: '" + value + "'");
            result.native_sources.push_back({display_path(path, root), file_hash(path)});
        }
        for (const auto& value : get_array(native, "include_dirs")) {
            auto path = native_path(value, true);
            result.native_include_dirs.push_back({display_path(path, root), tree_hash(path)});
        }
        for (const auto& value : get_array(native, "libraries")) {
            if (network_path(value)) config_error("004", "network libraries are unsupported: '" + value + "'");
            std::filesystem::path input(value);
            if (value.find('/') != std::string::npos || value.find('\\') != std::string::npos ||
                input.extension() == ".a" || input.extension() == ".so" || input.extension() == ".lib") {
                auto path = native_path(value, false);
                result.native_libraries.push_back({display_path(path, root), true, file_hash(path)});
            } else {
                if (value.empty() || value.front() == '-' ||
                    !std::all_of(value.begin(), value.end(), [](unsigned char c) {
                        return std::isalnum(c) || c == '_' || c == '+' || c == '.' || c == '-';
                    })) config_error("003", "invalid native library name '" + value + "'");
                result.native_libraries.push_back({value, false, {}});
            }
        }
        auto check_unique = [](const std::vector<LockedPath>& paths) {
            std::set<std::string> seen;
            for (const auto& path : paths)
                if (!seen.insert(path.path).second)
                    config_error("003", "duplicate native input '" + path.path + "'");
        };
        check_unique(result.native_sources);
        check_unique(result.native_include_dirs);
        std::set<std::string> seen_libraries;
        for (const auto& library : result.native_libraries)
            if (!seen_libraries.insert(library.value).second)
                config_error("003", "duplicate native library '" + library.value + "'");

        uint64_t manifest_hash = basis;
        hash_bytes(manifest_hash, "project.name"); hash_bytes(manifest_hash, result.name);
        hash_bytes(manifest_hash, "project.language"); hash_bytes(manifest_hash, result.language);
        hash_bytes(manifest_hash, "project.entry"); hash_bytes(manifest_hash, display_path(result.entry, root));
        hash_bytes(manifest_hash, "build.target"); hash_bytes(manifest_hash, result.target);
        hash_bytes(manifest_hash, "build.profile"); hash_bytes(manifest_hash, result.profile);
        hash_bytes(manifest_hash, "dependencies");
        for (const auto& dep : result.dependencies) {
            hash_bytes(manifest_hash, dep.name);
            hash_bytes(manifest_hash, dep.path);
        }
        hash_bytes(manifest_hash, "native.sources");
        for (const auto& item : result.native_sources) hash_bytes(manifest_hash, item.path);
        hash_bytes(manifest_hash, "native.include_dirs");
        for (const auto& item : result.native_include_dirs) hash_bytes(manifest_hash, item.path);
        hash_bytes(manifest_hash, "native.libraries");
        for (const auto& item : result.native_libraries) {
            hash_bytes(manifest_hash, item.local_file ? "file" : "name");
            hash_bytes(manifest_hash, item.value);
        }
        hash_bytes(manifest_hash, "native.external_roots");
        for (const auto& item : result.native_external_roots) hash_bytes(manifest_hash, item);
        result.manifest_hash = hex(manifest_hash);
        return result;
    }
};

} // namespace

std::string ResolvedManifest::lock_data(std::string_view toolchain) const {
    std::ostringstream out;
    out << "# Generated L001 local lock data; hashes are FNV-1a-64 freshness checks.\n"
        << "lock_version = 1\n"
        << "hash_algorithm = \"fnv1a64\"\n"
        << "backend = \"c17\"\n"
        << "toolchain = " << toml_quote(toolchain) << "\n"
        << "project = " << toml_quote(name) << "\n"
        << "language = " << toml_quote(language) << "\n"
        << "target = " << toml_quote(target) << "\n"
        << "profile = " << toml_quote(profile) << "\n"
        << "entry = " << toml_quote(entry.lexically_relative(root).generic_string()) << "\n"
        << "entry_hash = " << toml_quote(entry_hash) << "\n"
        << "manifest_hash = " << toml_quote(manifest_hash) << "\n";
    for (const auto& dep : dependencies)
        out << "\n[[dependency]]\nname = " << toml_quote(dep.name)
            << "\npath = " << toml_quote(dep.path)
            << "\ncontent_hash = " << toml_quote(dep.content_hash) << "\n";
    for (const auto& path : native_sources)
        out << "\n[[native_source]]\npath = " << toml_quote(path.path)
            << "\ncontent_hash = " << toml_quote(path.hash) << "\n";
    for (const auto& path : native_include_dirs)
        out << "\n[[native_include_dir]]\npath = " << toml_quote(path.path)
            << "\ncontent_hash = " << toml_quote(path.hash) << "\n";
    for (const auto& library : native_libraries) {
        out << "\n[[native_library]]\nkind = "
            << toml_quote(library.local_file ? "file" : "name")
            << "\nvalue = " << toml_quote(library.value) << "\n";
        if (library.local_file)
            out << "content_hash = " << toml_quote(library.content_hash) << "\n";
    }
    for (const auto& path : native_external_roots)
        out << "\n[[native_external_root]]\npath = " << toml_quote(path) << "\n";
    return out.str();
}

ResolvedManifest resolve_manifest(const std::filesystem::path& manifest_path) {
    try {
        auto result = Resolver().resolve(manifest_path);
        (void)manifest_packages(result);
        return result;
    }
    catch (const std::filesystem::filesystem_error& error) {
        config_error("005", "filesystem error while resolving manifest: " + std::string(error.what()));
    }
}

} // namespace l001
