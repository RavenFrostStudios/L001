// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace l001 {

struct ManifestError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct LockedPath {
    std::string path;
    std::string hash;
};

struct LockedDependency {
    std::string name;
    std::string path;
    std::string content_hash;
};

struct NativeLibraryInput {
    std::string value;
    bool local_file = false;
    std::string content_hash;
};

struct ResolvedManifest {
    std::filesystem::path root;
    std::filesystem::path entry;
    std::string name;
    std::string language;
    std::string target;
    std::string profile;
    std::vector<LockedDependency> dependencies;
    std::vector<LockedPath> native_sources;
    std::vector<LockedPath> native_include_dirs;
    std::vector<NativeLibraryInput> native_libraries;
    std::vector<std::string> native_external_roots;
    std::string entry_hash;
    std::string manifest_hash;
    std::vector<std::shared_ptr<const ResolvedManifest>> dependency_manifests;

    std::string lock_data(std::string_view toolchain = "unselected") const;
};

ResolvedManifest resolve_manifest(const std::filesystem::path& manifest_path);

// Parents precede dependencies for native library link order; diamonds contribute once.
inline std::vector<const ResolvedManifest*> manifest_packages(const ResolvedManifest& root) {
    std::map<std::filesystem::path, const ResolvedManifest*> packages;
    std::map<std::string, std::filesystem::path> names;
    std::set<std::filesystem::path> native_sources;
    std::map<std::filesystem::path, std::string> native_hashes;
    std::vector<const ResolvedManifest*> discovery;
    std::vector<const ResolvedManifest*> pending{&root};
    while (!pending.empty()) {
        const auto* package = pending.back();
        pending.pop_back();
        if (!packages.emplace(package->root, package).second) continue;
        if (packages.size() > 128)
            throw ManifestError("L001-CONFIG-006: too many local packages (limit 128)");
        std::string folded = package->name;
        for (char& c : folded)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        auto [found, inserted] = names.emplace(folded, package->root);
        if (!inserted && found->second != package->root)
            throw ManifestError("L001-CONFIG-003: conflicting local package name '" + package->name + "'");
        for (const auto& input : package->native_sources)
            if (!native_sources.insert((package->root / input.path).lexically_normal()).second)
                throw ManifestError("L001-CONFIG-003: native source is declared by multiple packages: '" + input.path + "'");
        auto input_hash = [&](const std::string& path, const std::string& hash) {
            auto resolved = (package->root / path).lexically_normal();
            auto [prior, added] = native_hashes.emplace(resolved, hash);
            if (!added && prior->second != hash)
                throw ManifestError("L001-CONFIG-005: native input changed during resolution: '" + path + "'");
        };
        for (const auto& input : package->native_sources) input_hash(input.path, input.hash);
        for (const auto& input : package->native_include_dirs) input_hash(input.path, input.hash);
        for (const auto& input : package->native_libraries)
            if (input.local_file) input_hash(input.value, input.content_hash);
        discovery.push_back(package);
        for (auto child = package->dependency_manifests.rbegin();
             child != package->dependency_manifests.rend(); ++child)
            pending.push_back(child->get());
    }
    std::map<std::filesystem::path, size_t> parents;
    for (const auto* package : discovery) {
        parents.try_emplace(package->root, 0);
        for (const auto& child : package->dependency_manifests) ++parents[child->root];
    }
    std::vector<const ResolvedManifest*> result;
    for (const auto* package : discovery)
        if (parents.at(package->root) == 0) result.push_back(package);
    for (size_t i = 0; i < result.size(); ++i)
        for (const auto& child : result[i]->dependency_manifests)
            if (--parents.at(child->root) == 0) result.push_back(packages.at(child->root));
    if (result.size() != packages.size()) throw ManifestError("L001-CONFIG-006: cyclic local packages");
    return result;
}

} // namespace l001
