// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include <filesystem>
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

    std::string lock_data(std::string_view toolchain = "unselected") const;
};

ResolvedManifest resolve_manifest(const std::filesystem::path& manifest_path);

} // namespace l001
