// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "invalidation.hpp"

#include <stdexcept>

int main() {
    l001::InvalidationState before;
    before.context_hash = "1111111111111111";
    before.modules["base"] = {"aaa", "ia", "ba", {}};
    before.modules["middle"] = {"bbb", "ib", "bb", {"base"}};
    before.modules["entry"] = {"ccc", "ic", "bc", {"middle"}};
    auto private_edit = before;
    private_edit.modules["base"].source_hash = "new-private";
    private_edit.modules["base"].body_hash = "new-body";
    auto local = l001::compare_invalidation(before, private_edit);
    if (local.invalidated != std::set<std::string>{"base"} ||
        !local.interface_changed.empty())
        throw std::runtime_error("private body edit spread to dependents");
    auto public_edit = before;
    public_edit.modules["base"].source_hash = "new-public";
    public_edit.modules["base"].interface_hash = "new-interface";
    auto transitive = l001::compare_invalidation(before, public_edit);
    if (transitive.invalidated != std::set<std::string>{"base", "middle", "entry"})
        throw std::runtime_error("public interface edit did not reach transitive dependent");
    auto runtime_edit = before;
    runtime_edit.context_hash = "2222222222222222";
    auto context = l001::compare_invalidation(before, runtime_edit);
    if (!context.context_changed || context.invalidated.size() != 3)
        throw std::runtime_error("runtime context change reused stale graph");
}
