// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "formatter.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace l001 {
namespace {

struct Delimiter {
    char kind;
    bool multiline;
};

bool word_like(const Token& token) {
    return token.kind == TokenKind::Identifier || token.kind == TokenKind::Keyword ||
           token.kind == TokenKind::FutureKeyword || token.kind == TokenKind::Integer ||
           token.kind == TokenKind::Float || token.kind == TokenKind::Text;
}

bool unary_context(std::string_view previous) {
    return previous.empty() || previous == "(" || previous == "[" || previous == "{" ||
           previous == "," || previous == ":" || previous == "=" || previous == "=>" ||
           previous == "return" || previous == "if" || previous == "while" ||
           previous == "in" || previous == ".." || previous == "&&" || previous == "||";
}

bool space_between(const Token& previous, const Token& current,
                   std::string_view before_previous) {
    std::string_view left = previous.text, right = current.text;
    if (right == ";" || right == "," || right == ")" || right == "]" ||
        right == "." || right == "?" || right == ":") return false;
    if (left == "(" || left == "[" || left == "." || left == "!") return false;
    if (right == "(" || right == "[") {
        return left == "if" || left == "while" || left == "match" || left == "for";
    }
    if (right == "{" && left == "!") return false;
    if (left == "&" || left == "&mut") return false;
    if (right == "&" && (left == "(" || left == ",")) return false;
    if (left == "-" && unary_context(before_previous)) return false;
    if (right == "!" && unary_context(left)) return false;
    if (word_like(previous) && word_like(current)) return true;
    if (left == "::" || right == "::") return false;
    if (left == "<" || right == ">" || left == ">" || right == "<") return true;
    return true;
}

class Writer {
public:
    Writer(const SourceSnapshot& source, const Cst& syntax) : source_(source), syntax_(syntax) {
        for (size_t child : syntax.nodes[syntax.root].children)
            starts_.insert(syntax.nodes[child].token_begin);
        for (const auto& node : syntax.nodes) {
            if (node.kind != CstKind::Type) continue;
            for (size_t i = node.token_begin; i < node.token_end; ++i) {
                std::string_view token = syntax.lexed.tokens[i].text;
                if (token == "<" || token == ">" || token == ">>") type_angles_.insert(i);
            }
        }
    }

    std::string write() {
        if (syntax_.nodes[syntax_.root].span.end != source_.bytes().size())
            throw std::logic_error("formatter CST does not match source snapshot");
        const auto& tokens = syntax_.lexed.tokens;
        for (size_t i = 0; i < tokens.size(); ++i) {
            const Token& token = tokens[i];
            bool end = token.kind == TokenKind::End;
            bool close_block = !end && token.text == "}" && !delimiters_.empty() &&
                               delimiters_.back().kind == '{' && delimiters_.back().multiline;
            if (close_block) --indent_;

            bool top_level = i && starts_.contains(i);
            if (top_level && !out_.empty()) line_break(2);
            bool commented = emit_trivia(token, top_level);
            if (!end) {
                if (!commented && !top_level && i) gap(i, tokens[i - 1], token,
                                                        i > 1 ? tokens[i - 2].text : "", close_block);
                append(token.text);
                if (token.text == "{" || token.text == "(" || token.text == "[") {
                    bool multiline = token.text == "{" &&
                        (i == 0 || tokens[i - 1].text != "!") &&
                        (i + 1 >= tokens.size() || tokens[i + 1].text != "}");
                    delimiters_.push_back({token.text.front(), multiline});
                    if (multiline) ++indent_;
                } else if (token.text == "}" || token.text == ")" || token.text == "]") {
                    if (!delimiters_.empty()) delimiters_.pop_back();
                }
            }
        }
        while (!out_.empty() && (out_.back() == ' ' || out_.back() == '\n')) out_.pop_back();
        out_ += '\n';
        return out_;
    }

private:
    const SourceSnapshot& source_;
    const Cst& syntax_;
    std::set<size_t> starts_;
    std::set<size_t> type_angles_;
    std::vector<Delimiter> delimiters_;
    std::string out_;
    int indent_ = 0;

    void append(std::string_view text) {
        if (out_.empty() || out_.back() == '\n') out_.append(static_cast<size_t>(indent_) * 4, ' ');
        out_.append(text);
    }

    void line_break(int count) {
        while (!out_.empty() && out_.back() == ' ') out_.pop_back();
        int present = 0;
        for (size_t p = out_.size(); p && out_[p - 1] == '\n'; --p) ++present;
        while (present < count) { out_ += '\n'; ++present; }
    }

    bool emit_trivia(const Token& token, bool top_level) {
        bool had_comment = false;
        bool saw_newline = top_level;
        for (size_t j = token.trivia_begin; j < token.trivia_end; ++j) {
            const Trivia& trivia = syntax_.lexed.trivia[j];
            if (trivia.kind == TriviaKind::Whitespace) {
                if (trivia.text.find_first_of("\r\n") != std::string::npos) saw_newline = true;
                continue;
            }
            if (!out_.empty()) {
                if (had_comment || saw_newline || trivia.kind == TriviaKind::DocComment)
                    line_break(1);
                else if (out_.back() != '\n') out_ += ' ';
            }
            std::string_view comment = trivia.text;
            // A CR before the line's LF is a line ending, not comment content.
            if (!comment.empty() && comment.back() == '\r') comment.remove_suffix(1);
            append(comment);
            line_break(1);
            saw_newline = true;
            had_comment = true;
        }
        return had_comment;
    }

    void gap(size_t index, const Token& previous, const Token& current,
             std::string_view before_previous, bool close_block) {
        std::string_view left = previous.text, right = current.text;
        if (close_block && left != "{") { line_break(1); return; }
        if (left == "{" && !delimiters_.empty() && delimiters_.back().multiline) {
            line_break(1); return;
        }
        if (left == ";") { line_break(1); return; }
        if (left == "," && !delimiters_.empty() &&
            delimiters_.back().kind == '{' && delimiters_.back().multiline) {
            line_break(1); return;
        }
        if (left == "}" && right != "else" && right != ";" && right != "," &&
            right != ")" && right != "]" && right != "." && right != "?") {
            line_break(1); return;
        }
        if ((right == "<" && type_angles_.contains(index)) ||
            (left == "<" && type_angles_.contains(index - 1)) ||
            ((right == ">" || right == ">>") && type_angles_.contains(index))) return;
        if (space_between(previous, current, before_previous)) out_ += ' ';
    }
};

} // namespace

std::string format_cst(const SourceSnapshot& source, const Cst& syntax) {
    return Writer(source, syntax).write();
}

} // namespace l001
