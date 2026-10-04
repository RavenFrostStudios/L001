// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include "modules.hpp"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace l001 {

struct ModuleCacheStamp {
    std::string source_hash;
    std::string interface_hash;
    std::string body_hash;
    std::vector<std::string> imports;
};

struct InvalidationState {
    std::string context_hash;
    std::string key;
    std::map<std::string, ModuleCacheStamp> modules;
};

struct InvalidationResult {
    bool context_changed = false;
    std::set<std::string> changed;
    std::set<std::string> interface_changed;
    std::set<std::string> body_changed;
    std::set<std::string> invalidated;
};

std::string cache_hash(std::string_view domain, std::string_view data);
std::string compiler_binary_hash();
std::string runtime_cache_epoch();
InvalidationState capture_invalidation_state(const ModuleBundle& bundle,
                                             std::string_view context);
InvalidationResult compare_invalidation(const std::optional<InvalidationState>& previous,
                                        const InvalidationState& current);
std::string serialize_invalidation_state(const InvalidationState& state);
std::optional<InvalidationState> parse_invalidation_state(std::string_view text);

} // namespace l001
