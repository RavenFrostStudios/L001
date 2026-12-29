// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "lexer.hpp"
#include "source.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using l001::Diagnostic;
using l001::LexedSource;
using l001::SourceSnapshot;
using l001::TokenKind;
using l001::TriviaKind;

static_assert(std::is_const_v<std::remove_reference_t<decltype(std::declval<SourceSnapshot&>().bytes())>>);

namespace {

int case_count = 0;

void expect(bool condition, const std::string& message) {
    ++case_count;
    if (!condition) throw std::runtime_error(message);
}

void expect_source_error(std::string bytes, size_t start, size_t end, const std::string& message) {
    try {
        SourceSnapshot snapshot(std::move(bytes));
        throw std::runtime_error("source unexpectedly accepted: " + message);
    } catch (const Diagnostic& error) {
        expect(error.span.start == start && error.span.end == end, "wrong source error span: " + message);
        expect(std::string(error.what()).find(message) != std::string::npos, "wrong source error: " + message);
    }
}

void expect_lex_error(const std::string& bytes, const std::string& message) {
    try {
        SourceSnapshot snapshot(bytes);
        (void)l001::lex(snapshot);
        throw std::runtime_error("source unexpectedly lexed: " + bytes);
    } catch (const Diagnostic& error) {
        expect(std::string(error.what()).find(message) != std::string::npos,
               "wrong lexer error for input: " + bytes);
    }
}

void test_snapshots() {
    std::string editable = "module app;";
    SourceSnapshot snapshot(editable, "memory.l001");
    editable[0] = 'X';
    expect(snapshot.bytes() == "module app;", "snapshot changed with caller buffer");
    expect(snapshot.path() == "memory.l001", "snapshot path lost");

    SourceSnapshot lines(std::string("a\n") + "\xCE\xB2" + "\n");
    expect(lines.line_starts() == std::vector<size_t>({0, 2, 5}), "line starts are not byte offsets");
    auto position = lines.line_column(4);
    expect(position.line == 2 && position.column == 3, "UTF-8 byte column is wrong");
    position = lines.line_column(5);
    expect(position.line == 3 && position.column == 1, "trailing line location is wrong");
}

void test_utf8_errors() {
    expect_source_error(std::string("a") + char(0xff) + "b", 1, 2, "UTF-8 leading");
    expect_source_error(std::string({char(0xc0), char(0xaf)}), 0, 2, "overlong UTF-8");
    expect_source_error(std::string({char(0xe2), char(0x82)}), 0, 2, "truncated UTF-8");
    expect_source_error(std::string({char(0xe2), '(', char(0xa1)}), 1, 2, "UTF-8 continuation");
    expect_source_error(std::string({char(0xe2), '('}), 1, 2, "UTF-8 continuation");
    expect_source_error(std::string({char(0xed), char(0xa0), char(0x80)}), 0, 3, "UTF-8 scalar");
    expect_source_error(std::string({char(0xf4), char(0x90), char(0x80), char(0x80)}), 0, 4,
                        "UTF-8 scalar");
}

void test_trivia_and_text() {
    std::string bytes = "/// caf" "\xC3\xA9" "\nlet t = \"" "\xE9\x9B\xAA" "\\u{1F600}\\0\"; // end\n";
    SourceSnapshot snapshot(bytes);
    LexedSource lexed = l001::lex(snapshot);
    expect(lexed.tokens.size() == 6, "wrong token count around comments");
    expect(lexed.tokens[0].text == "let" && lexed.tokens[0].kind == TokenKind::Keyword,
           "keyword after Unicode documentation comment missing");
    expect(lexed.tokens[3].kind == TokenKind::Text, "Text literal kind missing");
    std::string decoded = "\xE9\x9B\xAA" "\xF0\x9F\x98\x80";
    decoded.push_back('\0');
    expect(lexed.tokens[3].decoded == decoded && lexed.tokens[3].decoded.size() == 8,
           "Unicode escape or embedded NUL decoded incorrectly");
    expect(lexed.tokens[0].trivia_end > lexed.tokens[0].trivia_begin,
           "leading comment attachment missing");
    bool saw_doc = false;
    bool saw_line = false;
    for (const auto& trivia : lexed.trivia) {
        saw_doc |= trivia.kind == TriviaKind::DocComment &&
                   trivia.text == "/// caf" "\xC3\xA9";
        saw_line |= trivia.kind == TriviaKind::LineComment && trivia.text == "// end";
    }
    expect(saw_doc && saw_line, "line/documentation comments were not retained");
    expect(lexed.tokens.back().kind == TokenKind::End &&
           lexed.tokens.back().trivia_end == lexed.trivia.size(), "end trivia was lost");
    expect(lexed.trivia[0].span.start == 0 && lexed.trivia[0].span.end == 9,
           "Unicode documentation comment span is wrong");

    SourceSnapshot escapes(R"("\n\r\t\0\\\"\u{41}")");
    auto escaped = l001::lex(escapes);
    expect(escaped.tokens[0].kind == TokenKind::Text, "escape sample is not Text");
    expect(escaped.tokens[0].decoded == std::string("\n\r\t\0\\\"A", 7),
           "a supported Text escape decoded incorrectly");
}

void test_punctuation_and_keywords() {
    const std::vector<std::string> expected = {
        "(", ")", "{", "}", "[", "]", ";", ",", ".", ":", "+", "-", "*", "/", "%",
        "<", ">", "=", "!", "~", "&", "|", "^", "?", "->", "=>", "..", "&&", "||",
        "<<", ">>", "<=", ">=", "==", "!="
    };
    std::string bytes;
    for (const auto& spelling : expected) bytes += spelling + " ";
    SourceSnapshot snapshot(bytes);
    auto lexed = l001::lex(snapshot);
    expect(lexed.tokens.size() == expected.size() + 1, "punctuation token count is wrong");
    for (size_t i = 0; i < expected.size(); ++i)
        expect(lexed.tokens[i].kind == TokenKind::Punctuation && lexed.tokens[i].text == expected[i],
               "punctuation spelling is wrong: " + expected[i]);

    SourceSnapshot words("fn test thing requires ensures invariant old result property comptime verify");
    auto classified = l001::lex(words);
    expect(classified.tokens[0].kind == TokenKind::Keyword, "fn is not a keyword");
    expect(classified.tokens[1].kind == TokenKind::Keyword, "test is not a keyword");
    expect(classified.tokens[2].kind == TokenKind::Identifier, "ordinary identifier is reserved");
    for (size_t i = 3; i + 1 < classified.tokens.size(); ++i)
        expect(classified.tokens[i].kind == TokenKind::FutureKeyword,
               "future word was not reserved: " + classified.tokens[i].text);
}

void test_numbers_and_spans() {
    SourceSnapshot snapshot("12_345 0xDE_AD 1.25 7e-3 2_0.5_0E+2 0..10");
    auto lexed = l001::lex(snapshot);
    const std::vector<std::string> expected = {
        "12_345", "0xDE_AD", "1.25", "7e-3", "2_0.5_0E+2", "0", "..", "10"
    };
    expect(lexed.tokens.size() == expected.size() + 1, "numeric token count is wrong");
    for (size_t i = 0; i < expected.size(); ++i)
        expect(lexed.tokens[i].text == expected[i], "numeric spelling is wrong");
    expect(lexed.tokens[0].kind == TokenKind::Integer &&
           lexed.tokens[1].kind == TokenKind::Integer, "integer kind is wrong");
    expect(lexed.tokens[2].kind == TokenKind::Float &&
           lexed.tokens[3].kind == TokenKind::Float &&
           lexed.tokens[4].kind == TokenKind::Float, "float kind is wrong");
    expect(lexed.tokens[0].span.start == 0 && lexed.tokens[0].span.end == 6, "first byte span is wrong");
    expect(lexed.tokens[1].span.start == 7 && lexed.tokens[1].span.end == 14, "hex byte span is wrong");
    expect(lexed.tokens[6].kind == TokenKind::Punctuation, "range was swallowed as a float");
}

void test_malformed() {
    for (const auto& bytes : {"1__2", "1_", "0x_FF", "0x1__2", "3.4__5", "1e_2"})
        expect_lex_error(bytes, "underscore");
    expect_lex_error("0x", "hex literal needs a digit");
    expect_lex_error("1e+", "numeric part needs a digit");
    expect_lex_error("0b101", "binary literals are unsupported");
    expect_lex_error("\"\\x\"", "unsupported Text escape");
    expect_lex_error("\"\\u{}\"", "invalid Unicode escape");
    expect_lex_error("\"\\u{D800}\"", "not a scalar value");
    expect_lex_error("\"\\u{110000}\"", "not a scalar value");
    expect_lex_error("\"\\u{1234567}\"", "too long");
    expect_lex_error("\"unterminated", "unterminated Text literal");
    expect_lex_error("\"raw\nnewline\"", "newline in Text literal");
    expect_lex_error("\xC3\xA9", "unsupported character");
}

void test_limits() {
    expect_source_error(std::string(SourceSnapshot::max_bytes + 1, 'x'),
                        SourceSnapshot::max_bytes, SourceSnapshot::max_bytes + 1, "source exceeds");
    expect_lex_error(std::string(64 * 1024 + 1, 'a'), "token exceeds");
    expect_lex_error(std::string(100001, '+'), "token count exceeds");
}

} // namespace

int main() {
    try {
        test_snapshots();
        test_utf8_errors();
        test_trivia_and_text();
        test_punctuation_and_keywords();
        test_numbers_and_spans();
        test_malformed();
        test_limits();
        std::cout << "Source/lexer checks passed\nL001_CASES=" << case_count << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Source/lexer check failed: " << error.what() << '\n';
        return 1;
    }
}
