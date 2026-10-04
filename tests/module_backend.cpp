// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "../compiler/modules.hpp"

#include <cctype>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

int main() {
    std::vector<std::pair<std::string, std::string>> inputs = {
        {"a", "switch"}, {"aa", "switch"}, {"a_b", "c"}, {"a", "b_c"},
        {"a", "evil);system(\"touch PWNED\")"}, {"app", "l001_fn_main"}
    };
    std::set<std::string> mangled;
    for (const auto& [module, name] : inputs) {
        std::string symbol = l001::module_mangle(module, name);
        if (!mangled.insert(symbol).second) throw std::runtime_error("module symbol collision");
        for (unsigned char byte : symbol)
            if (!std::isalnum(byte) && byte != '_')
                throw std::runtime_error("module symbol escaped C identifier syntax");
    }
    if (l001::module_mangle("app", "a") == l001::module_mangle("app", "A"))
        throw std::runtime_error("case-distinct declarations collided");
    std::cout << "L001_CASES=7\n";
}
