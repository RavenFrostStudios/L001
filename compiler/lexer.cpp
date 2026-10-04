// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "lexer.hpp"

#include <cstdint>
#include <set>
#include <string_view>
#include <utility>

namespace l001 {
namespace {

constexpr size_t max_token_bytes = 64 * 1024;
constexpr size_t max_tokens = 100000;

bool ascii_letter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
bool decimal_digit(char c) { return c >= '0' && c <= '9'; }
bool hex_digit(char c) {
    return decimal_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
int hex_value(char c) {
    if (decimal_digit(c)) return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c - 'A' + 10;
}

TokenKind word_kind(std::string_view word) {
    static const std::set<std::string_view> future = {
        "requires", "ensures", "invariant", "old", "result", "test", "property", "comptime", "verify"
    };
    static const std::set<std::string_view> keywords = {
        "module", "import", "fn", "record", "enum", "const", "pub", "let", "var",
        "return", "if", "else", "while", "for", "in", "match", "break", "continue",
        "move", "mut", "true", "false", "extern", "Some", "None", "Ok", "Err",
        "I8", "I16", "I32", "I64", "U8", "U16", "U32", "U64", "USize", "F32", "F64",
        "Bool", "Unit", "Text", "Array", "Option", "Result"
    };
    if (future.contains(word)) return TokenKind::FutureKeyword;
    if (keywords.contains(word)) return TokenKind::Keyword;
    return TokenKind::Identifier;
}

void append_utf8(std::string& target, uint32_t scalar) {
    if (scalar <= 0x7f) {
        target.push_back(static_cast<char>(scalar));
    } else if (scalar <= 0x7ff) {
        target.push_back(static_cast<char>(0xc0 | (scalar >> 6)));
        target.push_back(static_cast<char>(0x80 | (scalar & 0x3f)));
    } else if (scalar <= 0xffff) {
        target.push_back(static_cast<char>(0xe0 | (scalar >> 12)));
        target.push_back(static_cast<char>(0x80 | ((scalar >> 6) & 0x3f)));
        target.push_back(static_cast<char>(0x80 | (scalar & 0x3f)));
    } else {
        target.push_back(static_cast<char>(0xf0 | (scalar >> 18)));
        target.push_back(static_cast<char>(0x80 | ((scalar >> 12) & 0x3f)));
        target.push_back(static_cast<char>(0x80 | ((scalar >> 6) & 0x3f)));
        target.push_back(static_cast<char>(0x80 | (scalar & 0x3f)));
    }
}

class Scanner {
public:
    explicit Scanner(const SourceSnapshot& source) : bytes(source.bytes()) {}

    LexedSource scan() {
        while (offset < bytes.size()) {
            char c = bytes[offset];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                whitespace();
            } else if (starts_with("//")) {
                comment();
            } else if (starts_with("/*")) {
                throw Diagnostic({offset, offset + 2}, "L001-SYN-005: block comments are unsupported");
            } else if (ascii_letter(c)) {
                word();
            } else if (decimal_digit(c)) {
                number();
            } else if (c == '"') {
                text_literal();
            } else {
                punctuation();
            }
        }
        result.tokens.push_back({TokenKind::End, "<end>", {offset, offset}, {}, trivia_cursor, result.trivia.size()});
        return std::move(result);
    }

private:
    std::string_view bytes;
    size_t offset = 0;
    size_t trivia_cursor = 0;
    LexedSource result;

    bool starts_with(std::string_view prefix) const { return bytes.substr(offset, prefix.size()) == prefix; }

    void check_token_size(size_t start) const {
        if (offset - start > max_token_bytes)
            throw Diagnostic({start, offset}, "token exceeds 64 KiB limit");
    }

    void add_token(TokenKind kind, size_t start, std::string decoded = {}) {
        check_token_size(start);
        if (result.tokens.size() >= max_tokens)
            throw Diagnostic({start, offset}, "token count exceeds 100000 limit");
        result.tokens.push_back({kind, std::string(bytes.substr(start, offset - start)),
                                 {start, offset}, std::move(decoded), trivia_cursor, result.trivia.size()});
        trivia_cursor = result.trivia.size();
    }

    void add_trivia(TriviaKind kind, size_t start) {
        result.trivia.push_back({kind, std::string(bytes.substr(start, offset - start)), {start, offset}});
    }

    void whitespace() {
        size_t start = offset;
        while (offset < bytes.size()) {
            char c = bytes[offset];
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n') break;
            ++offset;
        }
        add_trivia(TriviaKind::Whitespace, start);
    }

    void comment() {
        size_t start = offset;
        bool doc = starts_with("///");
        while (offset < bytes.size() && bytes[offset] != '\n') ++offset;
        add_trivia(doc ? TriviaKind::DocComment : TriviaKind::LineComment, start);
    }

    void word() {
        size_t start = offset++;
        while (offset < bytes.size() && (ascii_letter(bytes[offset]) || decimal_digit(bytes[offset]))) ++offset;
        add_token(word_kind(bytes.substr(start, offset - start)), start);
    }

    void scan_digits(bool hex, size_t literal_start) {
        bool saw_digit = false;
        bool previous_digit = false;
        while (offset < bytes.size()) {
            char c = bytes[offset];
            bool valid = hex ? hex_digit(c) : decimal_digit(c);
            if (valid) {
                saw_digit = true;
                previous_digit = true;
                ++offset;
            } else if (c == '_') {
                bool next_valid = offset + 1 < bytes.size() &&
                                  (hex ? hex_digit(bytes[offset + 1]) : decimal_digit(bytes[offset + 1]));
                if (!previous_digit || !next_valid)
                    throw Diagnostic({offset, offset + 1}, "underscore must separate digits");
                previous_digit = false;
                ++offset;
            } else {
                break;
            }
        }
        if (!saw_digit)
            throw Diagnostic({literal_start, offset}, hex ? "hex literal needs a digit" : "numeric part needs a digit");
    }

    void number() {
        size_t start = offset;
        if (starts_with("0b") || starts_with("0B"))
            throw Diagnostic({start, start + 2}, "binary literals are unsupported");
        if (starts_with("0x")) {
            offset += 2;
            scan_digits(true, start);
            add_token(TokenKind::Integer, start);
            return;
        }
        scan_digits(false, start);
        bool floating = false;
        if (offset + 1 < bytes.size() && bytes[offset] == '.' && decimal_digit(bytes[offset + 1])) {
            floating = true;
            ++offset;
            scan_digits(false, start);
        }
        if (offset < bytes.size() && (bytes[offset] == 'e' || bytes[offset] == 'E')) {
            floating = true;
            ++offset;
            if (offset < bytes.size() && (bytes[offset] == '+' || bytes[offset] == '-')) ++offset;
            scan_digits(false, start);
        }
        add_token(floating ? TokenKind::Float : TokenKind::Integer, start);
    }

    void text_literal() {
        size_t start = offset++;
        std::string decoded;
        while (offset < bytes.size()) {
            check_token_size(start);
            char c = bytes[offset++];
            if (c == '"') {
                add_token(TokenKind::Text, start, std::move(decoded));
                return;
            }
            if (c == '\n' || c == '\r')
                throw Diagnostic({offset - 1, offset}, "newline in Text literal");
            if (c != '\\') { decoded.push_back(c); continue; }

            size_t escape_start = offset - 1;
            if (offset == bytes.size()) throw Diagnostic({escape_start, offset}, "unterminated Text escape");
            char escape = bytes[offset++];
            switch (escape) {
            case 'n': decoded.push_back('\n'); break;
            case 'r': decoded.push_back('\r'); break;
            case 't': decoded.push_back('\t'); break;
            case '0': decoded.push_back('\0'); break;
            case '\\': decoded.push_back('\\'); break;
            case '"': decoded.push_back('"'); break;
            case 'u': {
                if (offset == bytes.size() || bytes[offset++] != '{')
                    throw Diagnostic({escape_start, offset}, "Unicode escape needs '{'");
                uint32_t scalar = 0;
                size_t digits = 0;
                while (offset < bytes.size() && hex_digit(bytes[offset])) {
                    if (++digits > 6) throw Diagnostic({escape_start, offset + 1}, "Unicode escape is too long");
                    scalar = (scalar << 4) | static_cast<uint32_t>(hex_value(bytes[offset++]));
                }
                if (digits == 0 || offset == bytes.size() || bytes[offset] != '}')
                    throw Diagnostic({escape_start, offset}, "invalid Unicode escape");
                ++offset;
                if (scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff))
                    throw Diagnostic({escape_start, offset}, "Unicode escape is not a scalar value");
                append_utf8(decoded, scalar);
                break;
            }
            default:
                throw Diagnostic({escape_start, offset}, "unsupported Text escape");
            }
        }
        throw Diagnostic({start, offset}, "unterminated Text literal");
    }

    void punctuation() {
        static const std::string_view pairs[] = {
            "->", "=>", "..", "&&", "||", "<<", ">>", "<=", ">=", "==", "!="
        };
        size_t start = offset;
        for (auto pair : pairs) {
            if (starts_with(pair)) {
                offset += pair.size();
                add_token(TokenKind::Punctuation, start);
                return;
            }
        }
        if (std::string_view("(){}[];,:.+-*/%<>=!~&|^?").find(bytes[offset]) != std::string_view::npos) {
            ++offset;
            add_token(TokenKind::Punctuation, start);
            return;
        }
        throw Diagnostic({start, start + 1}, "unsupported character or syntax");
    }
};

} // namespace

LexedSource lex(const SourceSnapshot& source) { return Scanner(source).scan(); }

} // namespace l001
