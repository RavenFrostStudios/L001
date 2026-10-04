// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "edit.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::filesystem::path file = argv[1];
    {
        std::ofstream output(file, std::ios::binary);
        output << "old";
    }
    std::map<std::filesystem::path, std::string> checked{{file, "old"}};
    try {
        l001::atomic_compare_replace(file, "old", "replacement", checked, [&] {
            std::ofstream output(file, std::ios::binary | std::ios::trunc);
            output << "concurrent";
        });
        return 3;
    } catch (const l001::EditError& error) {
        if (error.code != "L001-EDIT-004") return 4;
    }
    std::ifstream input(file, std::ios::binary);
    std::string bytes(std::istreambuf_iterator<char>{input}, {});
    if (bytes != "concurrent") return 5;
    input.close();
    for (const auto& entry : std::filesystem::directory_iterator(file.parent_path()))
        if (entry.path().filename().string().starts_with(file.filename().string() + ".edit-"))
            return 6;
    std::filesystem::path dependent = file.string() + ".dependent";
    {
        std::ofstream output(file, std::ios::binary | std::ios::trunc);
        output << "old";
    }
    {
        std::ofstream output(dependent, std::ios::binary);
        output << "caller";
    }
    checked.emplace(dependent, "caller");
    try {
        l001::atomic_compare_replace(file, "old", "replacement", checked, [&] {
            std::ofstream output(dependent, std::ios::binary | std::ios::trunc);
            output << "new caller";
        });
        return 7;
    } catch (const l001::EditError& error) {
        if (error.code != "L001-EDIT-004") return 8;
    }
    std::ifstream target_input(file, std::ios::binary);
    std::string target_bytes(std::istreambuf_iterator<char>{target_input}, {});
    if (target_bytes != "old") return 9;
    target_input.close();
    checked[dependent] = "new caller";
    try {
        l001::atomic_compare_replace(file, "old", "replacement", checked);
    } catch (const l001::EditError& error) {
        std::cerr << error.code << ": " << error.what() << '\n';
        return 10;
    }
    std::ifstream replaced_input(file, std::ios::binary);
    std::string replaced_bytes(std::istreambuf_iterator<char>{replaced_input}, {});
    if (replaced_bytes != "replacement") return 11;
    std::cout << "atomic conflicts and replacement passed\n";
    return 0;
}
