// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "parser.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace l001 {
namespace {

struct Failure { SyntaxError error; };

class Parser {
public:
    explicit Parser(LexedSource source) { tree.lexed = std::move(source); }

    Cst parse() {
        std::vector<size_t> children;
        if (!at("module")) report("L001-SYN-001", "expected module declaration", current().span);
        else attempt(children, [&] { return module(); }, false);
        while (!end() && tree.errors.size() < max_errors) {
            size_t before = pos;
            if (at("import")) attempt(children, [&] { return import_decl(); }, false);
            else attempt(children, [&] { return declaration(); }, false);
            if (pos == before) ++pos;
        }
        tree.root = node(CstKind::File, 0, std::move(children));
        tree.nodes[tree.root].span = {0, tree.lexed.tokens.back().span.start};
        return std::move(tree);
    }

private:
    static constexpr size_t max_errors = 20;
    Cst tree;
    size_t pos = 0;
    size_t pending_gt = 0;
    size_t depth = 0;

    struct Depth {
        Parser& parser;
        explicit Depth(Parser& p) : parser(p) {
            if (parser.depth >= 256) parser.fail("L001-SYN-007", "syntax nesting exceeds 256", parser.current().span);
            ++parser.depth;
        }
        ~Depth() { --parser.depth; }
    };

    const Token& current() const { return tree.lexed.tokens[pos]; }
    const Token& previous() const { return tree.lexed.tokens[pos ? pos - 1 : 0]; }
    bool end() const { return current().kind == TokenKind::End; }
    bool at(std::string_view s) const { return pending_gt == 0 && current().text == s; }
    bool take(std::string_view s) { if (at(s)) { ++pos; return true; } return false; }
    [[noreturn]] void fail(std::string code, std::string message, Span span) const {
        throw Failure{{std::move(code), std::move(message), span}};
    }
    void report(std::string code, std::string message, Span span) {
        if (tree.errors.size() < max_errors) tree.errors.push_back({std::move(code), std::move(message), span});
    }
    void check_future() const {
        if (current().kind == TokenKind::FutureKeyword)
            fail("L001-SYN-005", "unsupported syntax: " + current().text, current().span);
    }
    void expect(std::string_view s) {
        check_future();
        if (!take(s)) fail("L001-SYN-001", "expected '" + std::string(s) + "'", current().span);
    }
    std::string identifier() {
        check_future();
        if (current().kind != TokenKind::Identifier)
            fail("L001-SYN-001", "expected identifier", current().span);
        return tree.lexed.tokens[pos++].text;
    }
    bool name_token() const {
        if (current().kind == TokenKind::Identifier) return true;
        return at("Some") || at("None") || at("Ok") || at("Err");
    }
    std::string qualified_name() {
        std::string result = identifier();
        while (take(".")) result += "." + identifier();
        return result;
    }
    size_t node(CstKind kind, size_t begin, std::vector<size_t> children = {}, std::string detail = {}) {
        size_t end_token = pos;
        size_t start_byte = tree.lexed.tokens[std::min(begin, tree.lexed.tokens.size() - 1)].span.start;
        size_t end_byte = end_token > begin ? tree.lexed.tokens[end_token - 1].span.end : start_byte;
        tree.nodes.push_back({kind, {start_byte, end_byte}, begin, end_token, std::move(children), std::move(detail)});
        return tree.nodes.size() - 1;
    }
    size_t composite(CstKind kind, size_t begin, std::vector<size_t> children, std::string detail = {}) {
        return node(kind, begin, std::move(children), std::move(detail));
    }
    bool starter() const {
        return at("import") || at("pub") || at("fn") || at("record") ||
               at("enum") || at("const") || at("extern") || at("export") || at("test") || at("module");
    }
    void synchronize(bool block) {
        pending_gt = 0;
        while (!end()) {
            if (take(";")) return;
            if (at("}")) { if (!block) ++pos; return; }
            if (!block && starter()) return;
            ++pos;
        }
    }
    template<class F> void attempt(std::vector<size_t>& children, F&& parse_one, bool block) {
        try { children.push_back(parse_one()); }
        catch (const Failure& failure) {
            report(failure.error.code, failure.error.message, failure.error.span);
            synchronize(block);
        }
    }
    bool take_type_close() {
        if (pending_gt) { --pending_gt; return true; }
        if (take(">")) return true;
        if (take(">>")) { pending_gt = 1; return true; }
        return false;
    }
    void expect_type_close() {
        if (!take_type_close()) fail("L001-SYN-003", "expected '>' in type", current().span);
    }

    size_t module() { size_t b = pos; expect("module"); auto name = qualified_name(); expect(";"); return node(CstKind::Module, b, {}, name); }
    size_t import_decl() { size_t b = pos; expect("import"); auto name = qualified_name(); expect(";"); return node(CstKind::Import, b, {}, name); }

    size_t declaration() {
        size_t b = pos;
        bool pub = take("pub");
        if (at("fn")) return function(b, pub, false);
        if (at("record")) return record(b, pub);
        if (at("enum")) return enumeration(b, pub);
        if (at("const")) return constant(b, pub);
        if (at("extern")) {
            if (pub) fail("L001-SYN-005", "public extern declaration is unsupported", current().span);
            return extern_function();
        }
        if (at("export")) {
            if (pub) fail("L001-SYN-005", "public export declaration is unsupported", current().span);
            return export_function();
        }
        if (at("test")) {
            if (pub) fail("L001-SYN-005", "public test declaration is unsupported", current().span);
            return test_decl();
        }
        check_future();
        fail("L001-SYN-001", "expected declaration", current().span);
    }
    size_t function(size_t b, bool pub, bool external, bool exported_c = false) {
        expect("fn");
        auto name = identifier();
        expect("(");
        std::vector<size_t> children;
        if (!at(")")) {
            do { children.push_back(parameter()); } while (take(",") && !at(")"));
        }
        expect(")"); expect("->");
        children.push_back(type());
        if (at("!")) children.push_back(effects());
        if (external) expect(";");
        else children.push_back(block());
        return node(external ? CstKind::ExternFunction : CstKind::Function, b, std::move(children),
                    (exported_c ? "export_c " : pub ? "pub " : "") + name);
    }
    size_t extern_function() {
        size_t b = pos;
        expect("extern");
        if (current().kind != TokenKind::Text || current().decoded != "C")
            fail("L001-SYN-005", "only extern \"C\" is supported", current().span);
        ++pos;
        return function(b, false, true);
    }
    size_t export_function() {
        size_t b = pos;
        expect("export");
        if (current().kind != TokenKind::Text || current().decoded != "C")
            fail("L001-SYN-005", "only export \"C\" is supported", current().span);
        ++pos;
        return function(b, false, false, true);
    }
    size_t test_decl() {
        size_t b = pos;
        expect("test");
        if (current().kind != TokenKind::Text || current().decoded.empty())
            fail("L001-SYN-005", "test declaration requires a nonempty quoted name", current().span);
        std::string name = current().decoded;
        ++pos;
        std::vector<size_t> children;
        if (at("!")) children.push_back(effects());
        children.push_back(block());
        return node(CstKind::Test, b, std::move(children), std::move(name));
    }
    size_t parameter() {
        size_t b = pos;
        auto name = identifier(); expect(":");
        return node(CstKind::Parameter, b, {type()}, name);
    }
    size_t type() {
        Depth guard(*this);
        size_t b = pos;
        if (take("&")) { take("mut"); }
        check_future();
        static const std::set<std::string_view> builtins = {
            "I8", "I16", "I32", "I64", "U8", "U16", "U32", "U64", "USize",
            "F32", "F64", "Bool", "Unit", "Text", "Array", "Option", "Result"
        };
        if (current().kind != TokenKind::Identifier && !builtins.contains(current().text))
            fail("L001-SYN-003", "expected type", current().span);
        std::string name = current().text;
        ++pos;
        while (take(".")) name += "." + identifier();
        std::vector<size_t> args;
        if (take("<")) {
            do { args.push_back(type()); } while (take(","));
            expect_type_close();
        }
        return node(CstKind::Type, b, std::move(args), name);
    }
    size_t effects() {
        size_t b = pos; expect("!"); expect("{");
        if (!at("}")) {
            do { identifier(); } while (take(",") && !at("}"));
        }
        expect("}");
        return node(CstKind::Effects, b);
    }
    size_t record(size_t b, bool pub) {
        expect("record"); auto name = identifier(); expect("{");
        std::vector<size_t> fields;
        while (!at("}") && !end()) {
            size_t start = pos;
            auto field_name = identifier(); expect(":");
            fields.push_back(node(CstKind::Field, start, {type()}, field_name));
            if (!take(",")) break;
        }
        expect("}");
        return node(CstKind::Record, b, std::move(fields), (pub ? "pub " : "") + name);
    }
    size_t enumeration(size_t b, bool pub) {
        expect("enum"); auto name = identifier(); expect("{");
        std::vector<size_t> variants;
        while (!at("}") && !end()) {
            size_t start = pos;
            auto variant_name = identifier();
            std::vector<size_t> payload;
            if (take("(")) {
                if (!at(")")) do { payload.push_back(type()); } while (take(",") && !at(")"));
                expect(")");
            }
            variants.push_back(node(CstKind::Variant, start, std::move(payload), variant_name));
            if (!take(",")) break;
        }
        expect("}");
        return node(CstKind::Enum, b, std::move(variants), (pub ? "pub " : "") + name);
    }
    size_t constant(size_t b, bool pub) {
        expect("const"); auto name = identifier(); expect(":");
        std::vector<size_t> children{type()}; expect("=");
        children.push_back(expression()); expect(";");
        return node(CstKind::Constant, b, std::move(children), (pub ? "pub " : "") + name);
    }
    size_t block() {
        Depth guard(*this);
        size_t b = pos; expect("{");
        std::vector<size_t> statements;
        while (!at("}") && !end() && tree.errors.size() < max_errors) {
            if (starter()) fail("L001-SYN-001", "expected '}' before declaration", current().span);
            size_t before = pos;
            attempt(statements, [&] { return statement(); }, true);
            if (pos == before) ++pos;
        }
        expect("}");
        return node(CstKind::Block, b, std::move(statements));
    }
    size_t statement() {
        size_t b = pos;
        check_future();
        if (at("{")) return block();
        if (at("let") || at("var")) {
            std::string mode = current().text; ++pos;
            auto name = identifier();
            std::vector<size_t> children;
            if (take(":")) children.push_back(type());
            expect("="); children.push_back(expression()); expect(";");
            return node(CstKind::Binding, b, std::move(children), mode + " " + name);
        }
        if (take("return")) {
            std::vector<size_t> children;
            if (!at(";")) children.push_back(expression());
            expect(";"); return node(CstKind::Return, b, std::move(children));
        }
        if (take("break")) { expect(";"); return node(CstKind::Break, b); }
        if (take("continue")) { expect(";"); return node(CstKind::Continue, b); }
        if (take("if")) {
            std::vector<size_t> children{expression(0, true), block()};
            if (take("else")) children.push_back(at("if") ? statement() : block());
            return node(CstKind::IfStatement, b, std::move(children));
        }
        if (take("while")) return node(CstKind::While, b, {expression(0, true), block()});
        if (take("for")) {
            auto name = identifier(); expect("in");
            std::vector<size_t> children{expression(0, true)};
            expect(".."); children.push_back(expression(0, true)); children.push_back(block());
            return node(CstKind::For, b, std::move(children), name);
        }
        if (take("match")) {
            bool consuming = take("move");
            std::vector<size_t> children{expression(0, true)};
            expect("{");
            while (!at("}") && !end()) {
                size_t arm_start = pos;
                std::vector<size_t> arm{pattern()};
                if (at("if")) fail("L001-SYN-005", "match guards are unsupported", current().span);
                expect("=>"); arm.push_back(block());
                children.push_back(node(CstKind::MatchArm, arm_start, std::move(arm)));
                if (!take(",")) break;
            }
            expect("}"); return node(CstKind::Match, b, std::move(children), consuming ? "move" : "");
        }
        auto lhs = expression();
        if (take("=")) {
            auto kind = tree.nodes[lhs].kind;
            if (kind != CstKind::Name && kind != CstKind::FieldAccess && kind != CstKind::Index)
                fail("L001-SYN-005", "assignment target must be a place", tree.nodes[lhs].span);
            auto rhs = expression(); expect(";");
            return node(CstKind::Assignment, b, {lhs, rhs});
        }
        expect(";"); return node(CstKind::ExpressionStatement, b, {lhs});
    }
    size_t pattern() {
        Depth guard(*this);
        size_t b = pos;
        check_future();
        if (at("_") || current().kind == TokenKind::Integer || at("true") || at("false")) {
            ++pos; return node(CstKind::Pattern, b);
        }
        if (at("-") && pos + 1 < tree.lexed.tokens.size() &&
            tree.lexed.tokens[pos + 1].kind == TokenKind::Integer) {
            pos += 2; return node(CstKind::Pattern, b);
        }
        if (!name_token()) fail("L001-SYN-004", "expected pattern", current().span);
        std::string name = current().text; ++pos;
        while (take(".")) { name += "." + identifier(); }
        std::vector<size_t> payload;
        if (take("(")) {
            if (!at(")")) do { payload.push_back(pattern()); } while (take(",") && !at(")"));
            expect(")");
        }
        return node(CstKind::Pattern, b, std::move(payload), name);
    }

    static int precedence(std::string_view op) {
        if (op == "||") return 1;
        if (op == "&&") return 2;
        if (op == "|") return 3;
        if (op == "^") return 4;
        if (op == "&") return 5;
        if (op == "==" || op == "!=") return 6;
        if (op == "<" || op == "<=" || op == ">" || op == ">=") return 7;
        if (op == "<<" || op == ">>") return 8;
        if (op == "+" || op == "-") return 9;
        if (op == "*" || op == "/" || op == "%") return 10;
        return -1;
    }
    static bool relational(std::string_view op) {
        return op == "<" || op == "<=" || op == ">" || op == ">=";
    }
    size_t expression(int min_precedence = 0, bool stop_brace = false) {
        Depth guard(*this);
        size_t lhs = prefix(stop_brace);
        while (true) {
            if (at("(") || at("[") || at(".") || at("?") ||
                (!stop_brace && at("{") && tree.nodes[lhs].kind == CstKind::FieldAccess)) {
                size_t b = tree.nodes[lhs].token_begin;
                if (take("(")) {
                    std::vector<size_t> args{lhs};
                    if (!at(")")) do { args.push_back(expression()); } while (take(",") && !at(")"));
                    expect(")"); lhs = composite(CstKind::Call, b, std::move(args));
                } else if (take("[")) {
                    auto index = expression(); expect("]");
                    lhs = composite(CstKind::Index, b, {lhs, index});
                } else if (take(".")) {
                    auto field = identifier(); lhs = composite(CstKind::FieldAccess, b, {lhs}, field);
                } else if (take("{")) {
                    std::vector<size_t> fields;
                    while (!at("}") && !end()) {
                        size_t start = pos;
                        auto field = identifier(); expect(":");
                        fields.push_back(node(CstKind::Field, start, {expression()}, field));
                        if (!take(",")) break;
                    }
                    expect("}");
                    lhs = composite(CstKind::RecordExpression, b, std::move(fields));
                } else {
                    expect("?"); lhs = composite(CstKind::Try, b, {lhs});
                }
                continue;
            }
            auto op = current().text;
            int prec = pending_gt ? -1 : precedence(op);
            if (prec < min_precedence || prec < 0) break;
            if (relational(op) && tree.nodes[lhs].kind == CstKind::Binary &&
                relational(tree.nodes[lhs].detail))
                fail("L001-SYN-006", "comparison chains are unsupported", current().span);
            size_t b = tree.nodes[lhs].token_begin;
            ++pos;
            auto rhs = expression(prec + 1, stop_brace);
            lhs = composite(CstKind::Binary, b, {lhs, rhs}, op);
        }
        return lhs;
    }
    size_t prefix(bool stop_brace) {
        size_t b = pos;
        check_future();
        if (at("!") || at("-") || at("~") || at("move") || at("&")) {
            std::string op = current().text; ++pos;
            if (op == "&" && take("mut")) op = "&mut";
            return node(CstKind::Unary, b, {expression(11, stop_brace)}, op);
        }
        if (take("if")) {
            auto cond = expression(0, true);
            expect("{"); auto yes = expression(); expect("}"); expect("else");
            expect("{"); auto no = expression(); expect("}");
            return node(CstKind::IfExpression, b, {cond, yes, no});
        }
        if (take("match")) {
            bool consuming = take("move");
            std::vector<size_t> children{expression(0, true)};
            expect("{");
            while (!at("}") && !end()) {
                size_t arm_start = pos;
                std::vector<size_t> arm{pattern()};
                if (at("if")) fail("L001-SYN-005", "match guards are unsupported", current().span);
                expect("=>"); arm.push_back(expression());
                children.push_back(node(CstKind::MatchArm, arm_start, std::move(arm)));
                if (!take(",")) break;
            }
            expect("}");
            return node(CstKind::MatchExpression, b, std::move(children), consuming ? "move" : "");
        }
        if (take("(")) {
            if (take(")")) return node(CstKind::Literal, b, {}, "unit");
            auto inner = expression(); expect(")"); return node(CstKind::Group, b, {inner});
        }
        if (take("[")) {
            std::vector<size_t> elements;
            if (!at("]")) do { elements.push_back(expression()); } while (take(",") && !at("]"));
            expect("]"); return node(CstKind::ArrayExpression, b, std::move(elements));
        }
        if (current().kind == TokenKind::Integer || current().kind == TokenKind::Float ||
            current().kind == TokenKind::Text || at("true") || at("false")) {
            ++pos; return node(CstKind::Literal, b);
        }
        if (name_token()) {
            std::string name = current().text; ++pos;
            if (!stop_brace && at("{") && name != "None") {
                ++pos; std::vector<size_t> fields;
                while (!at("}") && !end()) {
                    size_t start = pos;
                    auto field = identifier(); expect(":");
                    fields.push_back(node(CstKind::Field, start, {expression()}, field));
                    if (!take(",")) break;
                }
                expect("}"); return node(CstKind::RecordExpression, b, std::move(fields), name);
            }
            return node(CstKind::Name, b, {}, name);
        }
        fail("L001-SYN-002", "expected expression", current().span);
    }
};

} // namespace

Cst parse_cst(LexedSource source) { return Parser(std::move(source)).parse(); }

const char* cst_kind_name(CstKind kind) {
    switch (kind) {
    case CstKind::File: return "file";
    case CstKind::Module: return "module";
    case CstKind::Import: return "import";
    case CstKind::Function: return "function";
    case CstKind::ExternFunction: return "extern function";
    case CstKind::Test: return "test";
    case CstKind::Record: return "record";
    case CstKind::Enum: return "enum";
    case CstKind::Constant: return "constant";
    case CstKind::Field: return "field";
    case CstKind::Variant: return "variant";
    case CstKind::Parameter: return "parameter";
    case CstKind::Type: return "type";
    case CstKind::Effects: return "effects";
    case CstKind::Block: return "block";
    case CstKind::Binding: return "binding";
    case CstKind::Assignment: return "assignment";
    case CstKind::Return: return "return";
    case CstKind::IfStatement: return "if statement";
    case CstKind::While: return "while";
    case CstKind::For: return "for";
    case CstKind::Match: return "match";
    case CstKind::MatchArm: return "match arm";
    case CstKind::Break: return "break";
    case CstKind::Continue: return "continue";
    case CstKind::ExpressionStatement: return "expression statement";
    case CstKind::Pattern: return "pattern";
    case CstKind::IfExpression: return "if expression";
    case CstKind::MatchExpression: return "match expression";
    case CstKind::ArrayExpression: return "array expression";
    case CstKind::RecordExpression: return "record expression";
    case CstKind::Call: return "call";
    case CstKind::Index: return "index";
    case CstKind::FieldAccess: return "field access";
    case CstKind::Try: return "try";
    case CstKind::Unary: return "unary";
    case CstKind::Binary: return "binary";
    case CstKind::Literal: return "literal";
    case CstKind::Name: return "name";
    case CstKind::Group: return "group";
    }
    return "unknown";
}

} // namespace l001
