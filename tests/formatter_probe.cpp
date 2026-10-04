// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "../compiler/lexer.hpp"
#include "../compiler/parser.hpp"
#include "../compiler/source.hpp"

#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

static std::string read(const char* path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot read source");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

static std::string comment(std::string value) {
    if (!value.empty() && value.back() == '\r') value.pop_back();
    return value;
}

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    try {
        l001::SourceSnapshot left(read(argv[1]), argv[1]);
        l001::SourceSnapshot right(read(argv[2]), argv[2]);
        auto a = l001::parse_cst(l001::lex(left));
        auto b = l001::parse_cst(l001::lex(right));
        if (!a.errors.empty() || !b.errors.empty() || a.lexed.tokens.size() != b.lexed.tokens.size())
            return 1;
        for (size_t i = 0; i < a.lexed.tokens.size(); ++i)
            if (a.lexed.tokens[i].kind != b.lexed.tokens[i].kind ||
                a.lexed.tokens[i].text != b.lexed.tokens[i].text) return 1;
        std::vector<std::pair<l001::TriviaKind, std::string>> ac, bc;
        for (const auto& item : a.lexed.trivia)
            if (item.kind != l001::TriviaKind::Whitespace) ac.emplace_back(item.kind, comment(item.text));
        for (const auto& item : b.lexed.trivia)
            if (item.kind != l001::TriviaKind::Whitespace) bc.emplace_back(item.kind, comment(item.text));
        return ac == bc ? 0 : 1;
    } catch (...) { return 1; }
}
