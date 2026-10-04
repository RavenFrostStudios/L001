// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include "source.hpp"

#include <string>
#include <vector>

namespace l001 {

enum class TokenKind { Identifier, Keyword, FutureKeyword, Integer, Float, Text, Punctuation, End };
enum class TriviaKind { Whitespace, LineComment, DocComment };

struct Token {
    TokenKind kind;
    std::string text;
    Span span;
    std::string decoded;
    size_t trivia_begin = 0;
    size_t trivia_end = 0;
};

struct Trivia {
    TriviaKind kind;
    std::string text;
    Span span;
};

struct LexedSource {
    std::vector<Token> tokens;
    std::vector<Trivia> trivia;
};

LexedSource lex(const SourceSnapshot& source);

} // namespace l001
