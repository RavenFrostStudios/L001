// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "lexer.hpp"
#include "formatter.hpp"
#include "edit.hpp"
#include "inspect.hpp"
#include "invalidation.hpp"
#include "manifest.hpp"
#include "metadata.hpp"
#include "mir.hpp"
#include "modules.hpp"
#include "parser.hpp"
#include "scalar.hpp"
#include "semantic.hpp"
#include "source.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cctype>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <thread>
#else
#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <utility>
#include <vector>

namespace {

using l001::Span;
bool json_diagnostics = false;
bool edit_response_emitted = false;
std::string emitted_c_json;
std::string emitted_metadata_json;
std::string emitted_hir_json;
std::string emitted_mir_json;
std::string emitted_inspection_json;
std::string emitted_invalidation_json;
bool has_program_streams = false;
std::string program_stdout_base64;
std::string program_stderr_base64;
bool program_stdout_truncated = false;
bool program_stderr_truncated = false;
struct DiagnosticRecord {
    std::string code;
    std::string category;
    std::string message;
    std::string file;
    std::optional<Span> span;
    size_t line = 0, column = 0, end_line = 0, end_column = 0;
    std::vector<std::string> related;
    std::vector<std::string> suggestions;
};
std::vector<DiagnosticRecord> diagnostic_records;

using l001::Diagnostic;
using l001::SourceSnapshot;
using l001::Span;
using l001::Token;
using l001::TokenKind;
using l001::SemanticModel;
using l001::SymbolId;

struct DepthGuard {
    size_t& depth;
    DepthGuard(size_t& value, Span at) : depth(value) {
        if (depth >= 256) throw Diagnostic(at, "expression nesting exceeds M0 limit (256)");
        ++depth;
    }
    ~DepthGuard() { --depth; }
};

struct Type {
    using Scalar = l001::ScalarType;
    static constexpr Scalar Unit = Scalar::Unit, Bool = Scalar::Bool;
    static constexpr Scalar I8 = Scalar::I8, I16 = Scalar::I16, I32 = Scalar::I32, I64 = Scalar::I64;
    static constexpr Scalar U8 = Scalar::U8, U16 = Scalar::U16, U32 = Scalar::U32;
    static constexpr Scalar U64 = Scalar::U64, USize = Scalar::USize;
    static constexpr Scalar F32 = Scalar::F32, F64 = Scalar::F64;
    Scalar scalar = Scalar::Unit;
    std::string record;
    bool enumeration = false;
    bool text = false;
    bool array = false;
    std::shared_ptr<Type> element;
    bool borrowed = false;
    bool mutable_borrow = false;
    Type() = default;
    Type(Scalar value) : scalar(value) {}
    explicit Type(std::string name, bool is_enum = false, bool is_text = false)
        : record(std::move(name)), enumeration(is_enum), text(is_text) {}
    bool is_record() const { return !record.empty() && !enumeration && !text && !array; }
    bool is_enum() const { return !record.empty() && enumeration && !text; }
    bool is_text() const { return text; }
    bool is_array() const { return array; }
    bool is_nominal() const { return !record.empty(); }
    operator Scalar() const { return scalar; }
    bool operator==(const Type& other) const {
        return scalar == other.scalar && record == other.record && enumeration == other.enumeration &&
               text == other.text && array == other.array && borrowed == other.borrowed &&
               mutable_borrow == other.mutable_borrow &&
               ((!element && !other.element) || (element && other.element && *element == *other.element));
    }
    bool operator==(Scalar other) const { return !is_nominal() && !borrowed && scalar == other; }
    friend bool operator==(Scalar left, const Type& right) { return right == left; }
};
std::string type_name(const Type& t) {
    return (t.borrowed ? (t.mutable_borrow ? "&mut " : "&") : "") +
           (t.is_nominal() ? t.record : std::string(l001::scalar_name(t.scalar)));
}
Type base_type(Type type) { type.borrowed = false; type.mutable_borrow = false; return type; }
Type borrow_type(Type type, bool mut) { type.borrowed = true; type.mutable_borrow = mut; return type; }
Type array_of(Type element) {
    Type type("Array<" + type_name(element) + ">");
    type.array = true;
    type.element = std::make_shared<Type>(std::move(element));
    return type;
}
std::optional<Type> standard_number_type(std::string_view operation, std::string_view prefix,
                                         bool allow_float = false) {
    if (!operation.starts_with(prefix) || operation.size() <= prefix.size()) return std::nullopt;
    std::string name(operation.substr(prefix.size()));
    if (name[0] < 'a' || name[0] > 'z') return std::nullopt;
    name[0] = static_cast<char>(name[0] - 'a' + 'A');
    if (name == "Usize") name = "USize";
    auto scalar = l001::scalar_from_name(name);
    if (!scalar || (!l001::integer_type(*scalar) &&
                    !(allow_float && l001::floating_type(*scalar)))) return std::nullopt;
    return Type(*scalar);
}
Type numeric_result(Type value) {
    return Type("Result<" + type_name(value) + ",NumericError>", true);
}

struct Expr {
    enum class Kind { Number, Float, Text, Bool, Unit, Name, Unary, Binary, Call, If, Record, Field, Variant,
                      Array, Index, Try } kind;
    Span span;
    std::string value;
    std::vector<std::unique_ptr<Expr>> args;
    std::vector<std::string> field_names;
    std::vector<Span> field_spans;
    Type type = Type::I64;
    uint64_t magnitude = 0;
    bool min_literal = false;
    bool called = false;
};
struct Param { std::string name; Type type; Span span; };
struct Statement {
    enum class Kind { Binding, Assignment, Return, Expression, Block, If, While, For, Break, Continue, Match } kind;
    Span span;
    std::string name;
    Span name_span;
    std::unique_ptr<Expr> target;
    bool mutable_binding = false;
    std::optional<Type> annotation;
    std::unique_ptr<Expr> value;
    std::unique_ptr<Expr> end_value;
    std::vector<Statement> children;
    std::vector<Statement> else_children;
    std::vector<Statement> arms;
    std::vector<Param> pattern_bindings;
    std::unique_ptr<Statement> else_if;
    bool has_else = false;
    bool consuming_match = false;
    Type inferred = Type::I64;
};
struct Function {
    std::string name;
    Span span;
    std::vector<Param> params;
    Type result;
    std::vector<Statement> statements;
    bool external = false;
};
struct Record { std::string name; Span span; std::vector<Param> fields; };
struct EnumVariant { std::string name; Span span; std::vector<Type> payload; };
struct Enumeration { std::string name; Span span; std::vector<EnumVariant> variants; };
struct Constant { std::string name; Span span; Type type; std::unique_ptr<Expr> value; };
struct Program { std::string module; std::vector<Record> records; std::vector<Enumeration> enums;
                 std::vector<Constant> constants; std::vector<Function> functions; };

class M0Parser {
public:
    M0Parser(const std::vector<Token>& input, const SemanticModel& model) : tokens(input), semantic(model) {}
    Program parse() {
        expect("module");
        Program program;
        program.module = identifier().text;
        expect(";");
        while (!at("<end>")) {
            take("pub");
            if (at("record")) program.records.push_back(record());
            else if (at("enum")) program.enums.push_back(enumeration());
            else if (at("const")) program.constants.push_back(constant());
            else if (at("extern")) program.functions.push_back(extern_function());
            else program.functions.push_back(function());
        }
        return program;
    }
private:
    const std::vector<Token>& tokens;
    const SemanticModel& semantic;
    size_t cursor = 0;
    size_t depth = 0;
    unsigned pending_type_gt = 0;
    const Token& current() const { return tokens[cursor]; }
    bool at(std::string_view value) const { return current().text == value; }
    bool take(std::string_view value) { if (at(value)) { ++cursor; return true; } return false; }
    Token expect(std::string_view value) {
        if (!at(value)) {
            if (current().kind == TokenKind::FutureKeyword)
                throw Diagnostic(current().span, "future keyword is unsupported: '" + current().text + "'");
            throw Diagnostic(current().span, "expected '" + std::string(value) + "'");
        }
        return tokens[cursor++];
    }
    Token identifier() {
        if (current().kind == TokenKind::FutureKeyword)
            throw Diagnostic(current().span, "future keyword is unsupported: '" + current().text + "'");
        if (current().kind == TokenKind::Keyword)
            throw Diagnostic(current().span, "reserved word cannot be an identifier");
        if (current().kind != TokenKind::Identifier)
            throw Diagnostic(current().span, "expected identifier");
        return tokens[cursor++];
    }
    Type type() {
        DepthGuard guard(depth, current().span);
        if (take("&")) {
            bool mut = take("mut");
            Type base = type();
            if (base.borrowed) throw Diagnostic(current().span, "nested borrow types are unsupported");
            return borrow_type(base, mut);
        }
        if (at("Array") || at("Option") || at("Result")) {
            Token start = tokens[cursor++];
            expect("<");
            std::vector<Type> args;
            if (!at(">") && !at(">>")) {
                do { args.push_back(type()); } while (take(","));
            }
            if (pending_type_gt) --pending_type_gt;
            else if (take(">>")) ++pending_type_gt;
            else expect(">");
            size_t required = start.text == "Result" ? 2 : 1;
            if (args.size() != required)
                throw Diagnostic(start.span, start.text + " requires " + std::to_string(required) +
                                             " generic type argument" + (required == 1 ? "" : "s"));
            for (const auto& arg : args)
                if (arg.borrowed)
                    throw Diagnostic(start.span, "borrow type cannot be stored in a generic payload");
            if (start.text == "Array") {
                Type result = array_of(args[0]);
                if (!semantic.array_layout(result.record))
                    throw Diagnostic(start.span, "internal array type layout is unavailable");
                return result;
            }
            std::string name = start.text + "<" + type_name(args[0]);
            if (required == 2) name += "," + type_name(args[1]);
            name += ">";
            if (!semantic.enum_layout(name))
                throw Diagnostic(start.span, "internal generic type layout is unavailable");
            return Type(name, true);
        }
        auto scalar = l001::scalar_from_name(current().text);
        if (scalar) { ++cursor; return *scalar; }
        if (take("Text")) return Type("Text", false, true);
        if (semantic.record_layout(current().text)) return Type(tokens[cursor++].text);
        if (semantic.enum_layout(current().text)) return Type(tokens[cursor++].text, true);
        throw Diagnostic(current().span, "unsupported type '" + current().text + "'");
    }
    Record record() {
        Token start = expect("record");
        Token name = identifier();
        expect("{");
        std::vector<Param> fields;
        while (!at("}") && !at("<end>")) {
            Token field = identifier();
            expect(":");
            fields.push_back({field.text, type(), field.span});
            if (fields.back().type.borrowed)
                throw Diagnostic(field.span, "borrow type cannot be stored in a record");
            if (!take(",")) break;
        }
        Token end = expect("}");
        return {name.text, {start.span.start, end.span.end}, std::move(fields)};
    }
    Enumeration enumeration() {
        Token start = expect("enum");
        Token name = identifier();
        expect("{");
        std::vector<EnumVariant> variants;
        while (!at("}") && !at("<end>")) {
            Token variant = identifier();
            EnumVariant item{variant.text, variant.span, {}};
            if (take("(")) {
                if (!at(")")) {
                    do {
                        item.payload.push_back(type());
                        if (item.payload.back().borrowed)
                            throw Diagnostic(variant.span, "borrow type cannot be stored in an enum");
                    } while (take(",") && !at(")"));
                }
                item.span.end = expect(")").span.end;
            }
            variants.push_back(std::move(item));
            if (!take(",")) break;
        }
        Token end = expect("}");
        return {name.text, {start.span.start, end.span.end}, std::move(variants)};
    }
    Constant constant() {
        Token start = expect("const");
        Token name = identifier();
        expect(":");
        Type declared = type();
        if (declared.borrowed) throw Diagnostic(start.span, "borrow type cannot be stored in a constant");
        expect("=");
        auto value = expression();
        Token end = expect(";");
        return {name.text, {start.span.start, end.span.end}, declared, std::move(value)};
    }
    Function function() {
        Token start = expect("fn");
        Token name = identifier();
        expect("(");
        std::vector<Param> params;
        if (!at(")")) {
            do {
                Token param = identifier();
                expect(":");
                params.push_back({param.text, type(), param.span});
            } while (take(",") && !at(")"));
        }
        expect(")");
        expect("->");
        Type result = type();
        if (result.borrowed) throw Diagnostic(start.span, "borrow cannot escape through a return type");
        if (take("!")) {
            expect("{");
            while (!at("}") && !at("<end>")) {
                identifier();
                if (!take(",")) break;
            }
            expect("}");
        }
        auto [statements, end] = block();
        return {name.text, {start.span.start, end.span.end}, std::move(params), result,
                std::move(statements)};
    }
    Function extern_function() {
        Token start = expect("extern");
        Token abi = current();
        if (abi.kind != TokenKind::Text || abi.decoded != "C")
            throw Diagnostic(abi.span, "only extern \"C\" is supported");
        ++cursor;
        expect("fn");
        Token name = identifier();
        expect("(");
        std::vector<Param> params;
        if (!at(")")) {
            do {
                Token param = identifier();
                expect(":");
                params.push_back({param.text, type(), param.span});
            } while (take(",") && !at(")"));
        }
        expect(")");
        expect("->");
        Type result = type();
        if (take("!")) {
            expect("{");
            while (!at("}") && !at("<end>")) {
                identifier();
                if (!take(",")) break;
            }
            expect("}");
        }
        Token end = expect(";");
        return {name.text, {start.span.start, end.span.end}, std::move(params), result, {}, true};
    }
    std::pair<std::vector<Statement>, Token> block() {
        DepthGuard guard(depth, current().span);
        expect("{");
        std::vector<Statement> statements;
        while (!at("}") && !at("<end>")) statements.push_back(statement());
        Token end = expect("}");
        return {std::move(statements), end};
    }
    Statement statement() {
        if (at("{")) {
            Token begin = current();
            auto [children, end] = block();
            Statement result;
            result.kind = Statement::Kind::Block;
            result.span = {begin.span.start, end.span.end};
            result.children = std::move(children);
            return result;
        }
        if (at("let") || at("var")) {
            Token begin = tokens[cursor++];
            Token local = identifier();
            Statement result;
            result.kind = Statement::Kind::Binding;
            result.name = local.text;
            result.name_span = local.span;
            result.mutable_binding = begin.text == "var";
            if (take(":")) {
                result.annotation = type();
                if (result.annotation->borrowed)
                    throw Diagnostic(local.span, "L001-UNSUPPORTED: borrow type cannot be stored in a local");
            }
            expect("=");
            result.value = expression();
            Token end = expect(";");
            result.span = {begin.span.start, end.span.end};
            return result;
        }
        if (at("if")) {
            Token begin = tokens[cursor++];
            Statement result;
            result.kind = Statement::Kind::If;
            result.value = expression();
            auto [yes, yes_end] = block();
            result.children = std::move(yes);
            Token end = yes_end;
            if (take("else")) {
                result.has_else = true;
                if (at("if")) {
                    result.else_if = std::make_unique<Statement>(statement());
                    end.span.end = result.else_if->span.end;
                } else {
                    auto [no, no_end] = block();
                    result.else_children = std::move(no);
                    end = no_end;
                }
            }
            result.span = {begin.span.start, end.span.end};
            return result;
        }
        if (at("while")) {
            Token begin = tokens[cursor++];
            Statement result;
            result.kind = Statement::Kind::While;
            result.value = expression();
            auto [body, end] = block();
            result.children = std::move(body);
            result.span = {begin.span.start, end.span.end};
            return result;
        }
        if (at("for")) {
            Token begin = tokens[cursor++];
            Token name = identifier();
            expect("in");
            Statement result;
            result.kind = Statement::Kind::For;
            result.name = name.text;
            result.name_span = name.span;
            result.value = expression();
            expect("..");
            result.end_value = expression();
            auto [body, end] = block();
            result.children = std::move(body);
            result.span = {begin.span.start, end.span.end};
            return result;
        }
        if (at("break") || at("continue")) {
            Token begin = tokens[cursor++];
            Statement result;
            result.kind = begin.text == "break" ? Statement::Kind::Break : Statement::Kind::Continue;
            result.span = {begin.span.start, expect(";").span.end};
            return result;
        }
        if (at("match")) {
            Token begin = tokens[cursor++];
            bool consuming = take("move");
            Statement result;
            result.kind = Statement::Kind::Match;
            result.consuming_match = consuming;
            result.value = expression();
            expect("{");
            while (!at("}") && !at("<end>")) {
                Token pattern = current();
                Statement arm;
                arm.kind = Statement::Kind::Block;
                arm.name_span = pattern.span;
                if (take("_")) {
                    arm.name = "_";
                } else if ((current().kind == TokenKind::Identifier &&
                            semantic.enum_layout(current().text)) ||
                           at("Some") || at("None") || at("Ok") || at("Err")) {
                    Token type_name = tokens[cursor++];
                    if (type_name.text == "Some" || type_name.text == "None" ||
                        type_name.text == "Ok" || type_name.text == "Err") arm.name = type_name.text;
                    else {
                        expect(".");
                        Token variant = identifier();
                        arm.name = type_name.text + "." + variant.text;
                    }
                    if (take("(")) {
                        if (!at(")")) {
                            do {
                                Token binding = current();
                                if (take("_")) arm.pattern_bindings.push_back({"_", Type::Unit, binding.span});
                                else {
                                    binding = identifier();
                                    arm.pattern_bindings.push_back({binding.text, Type::Unit, binding.span});
                                }
                            } while (take(",") && !at(")"));
                        }
                        expect(")");
                    }
                    arm.name_span.end = tokens[cursor - 1].span.end;
                } else if (at("true") || at("false") || current().kind == TokenKind::Integer ||
                           (at("-") && tokens[cursor + 1].kind == TokenKind::Integer)) {
                    arm.value = unary();
                    arm.name_span = arm.value->span;
                } else {
                    throw Diagnostic(pattern.span, "match pattern must be a variant, literal, or '_'");
                }
                expect("=>");
                auto [body, end] = block();
                arm.children = std::move(body);
                arm.span = {pattern.span.start, end.span.end};
                result.arms.push_back(std::move(arm));
                if (!take(",")) break;
            }
            result.span = {begin.span.start, expect("}").span.end};
            return result;
        }
        if (at("return")) {
            Token begin = tokens[cursor++];
            Statement result;
            result.kind = Statement::Kind::Return;
            if (!at(";")) result.value = expression();
            Token end = expect(";");
            result.span = {begin.span.start, end.span.end};
            return result;
        }
        auto left = expression();
        Statement result;
        result.span.start = left->span.start;
        if (take("=")) {
            if (left->kind != Expr::Kind::Name && left->kind != Expr::Kind::Field &&
                left->kind != Expr::Kind::Index)
                throw Diagnostic(left->span, "assignment target must be a mutable place");
            result.kind = Statement::Kind::Assignment;
            result.name = left->value;
            result.name_span = left->span;
            result.target = std::move(left);
            result.value = expression();
        } else {
            result.kind = Statement::Kind::Expression;
            result.value = std::move(left);
        }
        result.span.end = expect(";").span.end;
        return result;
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
    std::unique_ptr<Expr> expression(int minimum = 0) {
        auto left = unary();
        while (precedence(current().text) >= minimum) {
            Token op = tokens[cursor++];
            auto right = expression(precedence(op.text) + 1);
            auto node = std::make_unique<Expr>();
            node->kind = Expr::Kind::Binary;
            node->span = {left->span.start, right->span.end};
            node->value = op.text;
            node->args.push_back(std::move(left));
            node->args.push_back(std::move(right));
            left = std::move(node);
        }
        return left;
    }
    std::unique_ptr<Expr> unary() {
        DepthGuard guard(depth, current().span);
        if (at("-") || at("~") || at("!") || at("move") || at("&")) {
            Token op = tokens[cursor++];
            bool mut = op.text == "&" && take("mut");
            auto child = unary();
            auto node = std::make_unique<Expr>();
            node->kind = Expr::Kind::Unary;
            node->span = {op.span.start, child->span.end};
            node->value = mut ? "&mut" : op.text;
            node->args.push_back(std::move(child));
            return node;
        }
        return primary();
    }
    std::unique_ptr<Expr> field_suffix(std::unique_ptr<Expr> node) {
        while (at(".") || at("[") || at("?")) {
            if (take("?")) {
                auto question = std::make_unique<Expr>();
                question->kind = Expr::Kind::Try;
                question->span = {node->span.start, tokens[cursor - 1].span.end};
                question->args.push_back(std::move(node));
                node = std::move(question);
                continue;
            }
            if (take("[")) {
                auto index = expression();
                Token end = expect("]");
                auto access = std::make_unique<Expr>();
                access->kind = Expr::Kind::Index;
                access->span = {node->span.start, end.span.end};
                access->args.push_back(std::move(node));
                access->args.push_back(std::move(index));
                node = std::move(access);
            } else {
                take(".");
                Token field = identifier();
                auto access = std::make_unique<Expr>();
                access->kind = Expr::Kind::Field;
                access->span = {node->span.start, field.span.end};
                access->value = field.text;
                access->args.push_back(std::move(node));
                node = std::move(access);
            }
        }
        return node;
    }
    std::unique_ptr<Expr> primary() {
        if (at("if")) {
            Token begin = tokens[cursor++];
            auto node = std::make_unique<Expr>();
            node->kind = Expr::Kind::If;
            node->args.push_back(expression());
            expect("{");
            node->args.push_back(expression());
            expect("}");
            expect("else");
            expect("{");
            node->args.push_back(expression());
            node->span = {begin.span.start, expect("}").span.end};
            return field_suffix(std::move(node));
        }
        if (take("(")) {
            if (at(")")) {
                Token end = tokens[cursor++];
                auto node = std::make_unique<Expr>();
                node->kind = Expr::Kind::Unit;
                node->span = {tokens[cursor - 2].span.start, end.span.end};
                return node;
            }
            auto node = expression();
            expect(")");
            return field_suffix(std::move(node));
        }
        if (at("[")) {
            Token begin = tokens[cursor++];
            auto node = std::make_unique<Expr>();
            node->kind = Expr::Kind::Array;
            if (!at("]")) {
                do { node->args.push_back(expression()); } while (take(",") && !at("]"));
            }
            node->span = {begin.span.start, expect("]").span.end};
            return field_suffix(std::move(node));
        }
        Token token = current();
        if (token.kind == TokenKind::Integer) {
            ++cursor;
            auto node = std::make_unique<Expr>();
            node->kind = Expr::Kind::Number;
            node->span = token.span;
            node->value = token.text;
            return field_suffix(std::move(node));
        }
        if (token.kind == TokenKind::Float) {
            ++cursor;
            auto node = std::make_unique<Expr>();
            node->kind = Expr::Kind::Float;
            node->span = token.span;
            node->value = token.text;
            return field_suffix(std::move(node));
        }
        if (token.kind == TokenKind::Text) {
            ++cursor;
            auto node = std::make_unique<Expr>();
            node->kind = Expr::Kind::Text;
            node->span = token.span;
            node->value = token.decoded;
            return field_suffix(std::move(node));
        }
        if (at("true") || at("false")) {
            ++cursor;
            auto node = std::make_unique<Expr>();
            node->kind = Expr::Kind::Bool;
            node->span = token.span;
            node->value = token.text;
            return node;
        }
        if (at("Some") || at("None") || at("Ok") || at("Err")) token = tokens[cursor++];
        else token = identifier();
        auto node = std::make_unique<Expr>();
        node->kind = Expr::Kind::Name;
        node->span = token.span;
        node->value = token.text;
        while (true) {
            if (take(".")) {
                Token field = identifier();
                if (node->kind == Expr::Kind::Name &&
                    (node->value == "std" || node->value.starts_with("std."))) {
                    node->value += "." + field.text;
                    node->span.end = field.span.end;
                } else if (node->kind == Expr::Kind::Name && semantic.enum_layout(node->value)) {
                    node->kind = Expr::Kind::Variant;
                    node->value += "." + field.text;
                    node->span.end = field.span.end;
                } else {
                    auto access = std::make_unique<Expr>();
                    access->kind = Expr::Kind::Field;
                    access->span = {node->span.start, field.span.end};
                    access->value = field.text;
                    access->args.push_back(std::move(node));
                    node = std::move(access);
                }
            } else if ((node->kind == Expr::Kind::Name || node->kind == Expr::Kind::Variant) && take("(")) {
                bool variant = node->kind == Expr::Kind::Variant;
                node->called = true;
                if (!variant) node->kind = Expr::Kind::Call;
                if (!at(")")) {
                    do { node->args.push_back(expression()); } while (take(",") && !at(")"));
                }
                node->span.end = expect(")").span.end;
            } else if (node->kind == Expr::Kind::Name &&
                       semantic.record_layout(node->value) && take("{")) {
                node->kind = Expr::Kind::Record;
                while (!at("}") && !at("<end>")) {
                    Token field = identifier();
                    node->field_names.push_back(field.text);
                    node->field_spans.push_back(field.span);
                    expect(":");
                    node->args.push_back(expression());
                    if (!take(",")) break;
                }
                node->span.end = expect("}").span.end;
            } else if (take("[")) {
                auto index = expression();
                Token end = expect("]");
                auto access = std::make_unique<Expr>();
                access->kind = Expr::Kind::Index;
                access->span = {node->span.start, end.span.end};
                access->args.push_back(std::move(node));
                access->args.push_back(std::move(index));
                node = std::move(access);
            } else if (take("?")) {
                auto question = std::make_unique<Expr>();
                question->kind = Expr::Kind::Try;
                question->span = {node->span.start, tokens[cursor - 1].span.end};
                question->args.push_back(std::move(node));
                node = std::move(question);
            } else break;
        }
        return node;
    }
};

uint64_t parse_magnitude(const Expr& expr) {
    std::string plain;
    bool hex = expr.value.starts_with("0x");
    for (size_t i = hex ? 2 : 0; i < expr.value.size(); ++i) {
        char c = expr.value[i];
        if (c != '_') plain += c;
    }
    uint64_t value = 0;
    auto result = std::from_chars(plain.data(), plain.data() + plain.size(), value, hex ? 16 : 10);
    if (result.ec != std::errc{} || result.ptr != plain.data() + plain.size())
        throw Diagnostic(expr.span, "integer literal is too large");
    return value;
}

long double parse_float(const Expr& expr, Type target) {
    std::string plain;
    for (char c : expr.value) if (c != '_') plain += c;
    long double value = 0;
    auto parsed = std::from_chars(plain.data(), plain.data() + plain.size(), value,
                                  std::chars_format::general);
    if (parsed.ec != std::errc{} || parsed.ptr != plain.data() + plain.size() || !std::isfinite(value))
        throw Diagnostic(expr.span, "floating literal out of range");
    long double maximum = target == Type::F32 ? std::numeric_limits<float>::max() :
                          std::numeric_limits<double>::max();
    if (std::fabs(value) > maximum || (value != 0 &&
        (target == Type::F32 ? static_cast<long double>(static_cast<float>(value)) == 0 :
                              static_cast<long double>(static_cast<double>(value)) == 0)))
        throw Diagnostic(expr.span, "floating literal exceeds " + type_name(target));
    return value;
}

struct LocalInfo { Type type; bool mutable_binding; SymbolId symbol; };
using Environment = std::map<std::string, LocalInfo>;

class Checker {
public:
    Checker(Program& input, SemanticModel& model) : program(input), semantic(model) {
        std::set<std::string> names;
        for (auto& fn : program.functions) {
            if (!names.insert(fn.name).second)
                throw Diagnostic(fn.span, "duplicate function '" + fn.name + "'");
            auto symbol = semantic.function_symbol(fn.name);
            if (!symbol) throw Diagnostic(fn.span, "internal function resolution error");
            if (!functions.emplace(*symbol, &fn).second)
                throw Diagnostic(fn.span, "duplicate function '" + fn.name + "'");
        }
    }
    void check(bool library = false) {
        for (auto& record : program.records) {
            if (l001::scalar_from_name(record.name) || record_declarations.contains(record.name) ||
                semantic.enum_layout(record.name) || semantic.function_symbol(record.name))
                throw Diagnostic(record.span, "duplicate or reserved record name '" + record.name + "'");
            record_declarations.emplace(record.name, &record);
            std::set<std::string> fields;
            for (const auto& field : record.fields)
                if (!fields.insert(field.name).second)
                    throw Diagnostic(field.span, "duplicate field '" + field.name + "' in record '" + record.name + "'");
        }
        for (auto& enumeration : program.enums) {
            if (l001::scalar_from_name(enumeration.name) || enum_declarations.contains(enumeration.name) ||
                record_declarations.contains(enumeration.name) || semantic.function_symbol(enumeration.name))
                throw Diagnostic(enumeration.span, "duplicate or reserved enum name '" + enumeration.name + "'");
            enum_declarations.emplace(enumeration.name, &enumeration);
            if (enumeration.variants.empty())
                throw Diagnostic(enumeration.span, "enum requires at least one variant");
            std::set<std::string> variants;
            for (const auto& variant : enumeration.variants)
                if (!variants.insert(variant.name).second)
                    throw Diagnostic(variant.span, "duplicate variant '" + variant.name + "'");
        }
        std::map<std::string, unsigned> visit_state;
        std::map<std::string, bool> copy_state;
        std::function<bool(Type, Span)> visit = [&](Type type, Span at) -> bool {
            if (type.is_text()) return false;
            if (type.is_array()) {
                if (!visit(*type.element, at))
                    throw Diagnostic(at, "Array element type must be Copy; " +
                                         type_name(*type.element) + " is owned");
                return false;
            }
            if (!type.is_nominal()) return true;
            if (visit_state[type.record] == 1)
                throw Diagnostic(at, "recursive inline " + std::string(type.is_enum() ? "enum" : "record") +
                                     " layout for '" + type.record + "'");
            if (visit_state[type.record] == 2) return copy_state.at(type.record);
            visit_state[type.record] = 1;
            bool copy = true;
            if (type.is_record()) {
                auto found = record_declarations.find(type.record);
                if (found == record_declarations.end()) {
                    if (type.record != "IoError" || !semantic.record_layout(type.record))
                        throw Diagnostic(at, "unknown record type '" + type.record + "'");
                    copy = true;
                } else {
                    for (const auto& field : found->second->fields)
                        copy = visit(field.type, field.span) && copy;
                }
                if (copy) semantic.mark_record_copy(type.record);
                else semantic.mark_record_owned(type.record);
            } else {
                auto found = enum_declarations.find(type.record);
                if (found != enum_declarations.end()) {
                    for (const auto& variant : found->second->variants)
                        for (Type payload : variant.payload)
                            copy = visit(payload, variant.span) && copy;
                } else {
                    const auto* layout = semantic.enum_layout(type.record);
                    if (!layout || !layout->builtin)
                        throw Diagnostic(at, "unknown enum type '" + type.record + "'");
                    for (const auto& variant : layout->variants)
                        for (auto payload : variant.payload)
                            copy = visit(checked_type(payload), variant.origin.span) && copy;
                }
                if (copy) semantic.mark_enum_copy(type.record);
                else semantic.mark_enum_owned(type.record);
            }
            visit_state[type.record] = 2;
            copy_state[type.record] = copy;
            return copy;
        };
        for (const auto& record : program.records) visit(Type(record.name), record.span);
        for (const auto& enumeration : program.enums) visit(Type(enumeration.name, true), enumeration.span);
        for (const auto& [name, layout] : semantic.enums())
            if (layout.builtin) visit(Type(name, true), layout.origin.span);
        for (const auto& [name, layout] : semantic.arrays()) {
            (void)name;
            visit(array_of(checked_type(layout.element)), layout.origin.span);
        }
        for (auto& constant : program.constants) {
            if (constant_declarations.contains(constant.name) || record_declarations.contains(constant.name) ||
                enum_declarations.contains(constant.name) ||
                semantic.function_symbol(constant.name))
                throw Diagnostic(constant.span, "duplicate top-level name '" + constant.name + "'");
            if (constant.type.is_nominal())
                throw Diagnostic(constant.span, "top-level constant requires scalar type");
            auto symbol = semantic.constant_symbol(constant.name);
            if (!symbol) throw Diagnostic(constant.span, "internal constant resolution error");
            constant_declarations.emplace(constant.name, std::make_pair(*symbol, &constant));
        }
        for (auto& constant : program.constants) evaluate_constant(constant.name);
        auto main_symbol = semantic.function_symbol("main");
        auto main = main_symbol ? functions.find(*main_symbol) : functions.end();
        if (main == functions.end() && !library)
            throw Diagnostic({0, 0}, "missing fn main() -> I32");
        if (main != functions.end() && (main->second->external || !main->second->params.empty() ||
                                       main->second->result != Type::I32))
            throw Diagnostic(main->second->span, "main must have signature fn main() -> I32");
        auto ffi_type = [&](Type type, Span at, bool result) {
            if (type.borrowed)
                throw Diagnostic(at, "L001-FFI-001: borrowed values cannot cross extern C; native retention cannot be checked");
            if (type.is_text() || type.is_array() || type.is_enum())
                throw Diagnostic(at, "L001-FFI-001: owned Text/Array and enum types cannot cross extern C");
            if (type.is_record()) {
                auto found = record_declarations.find(type.record);
                if (found == record_declarations.end() || found->second->fields.empty())
                    throw Diagnostic(at, "L001-FFI-001: extern C record must be a nonempty plain record");
                for (const auto& field : found->second->fields)
                    if (field.type.is_nominal() || field.type.scalar == Type::Unit || field.type.borrowed)
                        throw Diagnostic(at, "L001-FFI-001: extern C plain record fields must be non-Unit scalars");
            } else if (type.scalar == Type::Unit && !result) {
                throw Diagnostic(at, "L001-FFI-001: Unit is supported only as an extern C return type");
            }
        };
        for (auto& fn : program.functions) {
            if (fn.external) {
                static const std::set<std::string> c_keywords = {
                    "auto", "break", "case", "char", "const", "continue", "default", "do",
                    "double", "else", "enum", "extern", "float", "for", "goto", "if",
                    "inline", "int", "long", "register", "restrict", "return", "short",
                    "signed", "sizeof", "static", "struct", "switch", "typedef", "union",
                    "unsigned", "void", "volatile", "while", "_Alignas", "_Alignof",
                    "_Atomic", "_Bool", "_Complex", "_Generic", "_Imaginary",
                    "_Noreturn", "_Static_assert", "_Thread_local"
                };
                if (c_keywords.contains(fn.name) || fn.name.starts_with("_") ||
                    fn.name.starts_with("l001_fn_") ||
                    fn.name.starts_with("l001_record_") || fn.name.starts_with("l001_enum_") ||
                    fn.name.starts_with("l001_array_") || fn.name.starts_with("l001_text_") ||
                    fn.name.starts_with("l001_wrap_") || fn.name.starts_with("l001_fs_") ||
                    fn.name.starts_with("l001_num_") || fn.name.starts_with("l001_process_") ||
                    fn.name.starts_with("l001_console_") || fn.name.starts_with("l001_v_") ||
                    fn.name.starts_with("l001_param_") || fn.name.starts_with("l001_field_") ||
                    fn.name.starts_with("l001_block_") || fn.name.starts_with("l001_drop_") ||
                    fn.name == "l001_panic" || fn.name == "l001_trap" ||
                    fn.name == "l001_valid_utf8" ||
                    fn.name == "panic" || fn.name == "main")
                    throw Diagnostic(fn.span, "L001-FFI-001: extern C symbol is reserved by C or the compiler");
                ffi_type(fn.result, fn.span, true);
                for (const auto& param : fn.params) ffi_type(param.type, param.span, false);
                continue;
            }
            current_result = fn.result;
            Environment locals;
            SymbolId owner = *semantic.function_symbol(fn.name);
            for (const auto& param : fn.params) {
                if (constant_declarations.contains(param.name))
                    throw Diagnostic(param.span, "shadowing or duplicate local '" + param.name + "'");
                auto symbol = semantic.parameter_symbol(owner, param.name);
                if (!symbol) throw Diagnostic(param.span, "internal parameter resolution error");
                if (!locals.emplace(param.name, LocalInfo{param.type, param.type.mutable_borrow, *symbol}).second)
                    throw Diagnostic(param.span, "duplicate parameter '" + param.name + "'");
            }
            if (check_statements(fn.statements, locals, owner, fn.result, 0) & Falls)
                throw Diagnostic(fn.span, "missing return in function '" + fn.name + "'");
            MoveState move_state;
            for (const auto& param : fn.params)
                if (!param.type.borrowed && !copy_type(param.type)) move_state.emplace(param.name, true);
            scan_moves(fn.statements, std::move(move_state));
        }
    }
private:
    Program& program;
    SemanticModel& semantic;
    std::map<SymbolId, Function*> functions;
    std::map<std::string, Record*> record_declarations;
    std::map<std::string, Enumeration*> enum_declarations;
    std::map<std::string, std::pair<SymbolId, Constant*>> constant_declarations;
    std::map<std::string, std::pair<SymbolId, l001::ScalarConstant>> constant_values;
    std::set<std::string> evaluating_constants;
    size_t depth = 0;
    Type current_result = Type::Unit;
    enum Flow : unsigned { Falls = 1, Returns = 2, Breaks = 4, Continues = 8 };
    using MoveState = std::map<std::string, bool>;
    using ActiveBorrows = std::map<std::string, bool>;
    struct MoveFlow {
        std::optional<MoveState> fall;
        std::vector<MoveState> breaks;
        std::vector<MoveState> continues;
    };
    static MoveState project(const MoveState& state, const MoveState& shape) {
        MoveState result;
        for (const auto& [name, ignored] : shape) {
            (void)ignored;
            result.emplace(name, state.at(name));
        }
        return result;
    }
    static MoveState meet(MoveState left, const MoveState& right) {
        for (auto& [name, available] : left) available = available && right.at(name);
        return left;
    }
    static void append_states(std::vector<MoveState>& into, std::vector<MoveState> from,
                              const MoveState& shape) {
        for (auto& state : from) into.push_back(project(state, shape));
    }
    static std::optional<std::string> root_of(const Expr& expr) {
        if (expr.kind == Expr::Kind::Name) return expr.value;
        if (expr.kind == Expr::Kind::Field || expr.kind == Expr::Kind::Index)
            return root_of(*expr.args[0]);
        return std::nullopt;
    }
    void consume_enum_subject(const Expr& subject, MoveState& state, ActiveBorrows* active = nullptr) {
        if (subject.kind == Expr::Kind::Name && !copy_type(subject.type)) {
            auto found = state.find(subject.value);
            if (found == state.end())
                throw Diagnostic(subject.span, "owned extraction from a borrowed value is not allowed");
            if (!found->second) throw Diagnostic(subject.span, "use after move of '" + subject.value + "'");
            if (active && active->contains(subject.value))
                throw Diagnostic(subject.span, "move overlaps active borrow of root '" + subject.value + "'");
            found->second = false;
            semantic.annotate_type(subject.span, l001::HirKind::Name, hir_type(subject.type),
                                   l001::OwnershipMode::Moved);
        } else scan_move_expr(subject, state, false, active);
    }
    void scan_move_expr(const Expr& expr, MoveState& state, bool place_read = false,
                        ActiveBorrows* active = nullptr) {
        if (expr.kind == Expr::Kind::Try) {
            consume_enum_subject(*expr.args[0], state, active);
            return;
        }
        if (expr.kind == Expr::Kind::Unary && (expr.value == "&" || expr.value == "&mut")) {
            const Expr& child = *expr.args[0];
            auto root = root_of(child);
            bool mut = expr.value == "&mut";
            if (root && active) {
                if (auto found = active->find(*root); found != active->end() && (found->second || mut))
                    throw Diagnostic(expr.span, "overlapping borrow of root '" + *root + "'");
                active->insert_or_assign(*root, mut);
            }
            if (root) {
                if (auto found = state.find(*root); found != state.end() && !found->second)
                    throw Diagnostic(child.span, "borrow of moved value '" + *root + "'");
                scan_move_expr(child, state, true, nullptr);
            } else scan_move_expr(child, state, true, active);
            return;
        }
        if (expr.kind == Expr::Kind::Name) {
            if (active && active->contains(expr.value) && active->at(expr.value) && !expr.type.borrowed)
                throw Diagnostic(expr.span, "read overlaps mutable borrow of root '" + expr.value + "'");
            if (expr.type.borrowed && active) {
                bool mut = expr.type.mutable_borrow;
                if (auto found = active->find(expr.value); found != active->end() && (found->second || mut))
                    throw Diagnostic(expr.span, "overlapping borrow of root '" + expr.value + "'");
                active->insert_or_assign(expr.value, mut);
            }
            if (!copy_type(expr.type)) {
                auto found = state.find(expr.value);
                if (found == state.end()) {
                    if (place_read) return;
                    throw Diagnostic(expr.span, "owned value requires a local place");
                }
                if (!found->second) throw Diagnostic(expr.span, "use after move of '" + expr.value + "'");
                if (!place_read)
                    throw Diagnostic(expr.span, "owned value '" + expr.value + "' requires explicit move");
            }
            return;
        }
        if (expr.kind == Expr::Kind::Unary && expr.value == "move") {
            const Expr& place = *expr.args[0];
            if (place.kind != Expr::Kind::Name)
                throw Diagnostic(expr.span, "move requires a whole local or parameter");
            if (!copy_type(place.type)) {
                if (active && active->contains(place.value))
                    throw Diagnostic(expr.span, "move overlaps active borrow of root '" + place.value + "'");
                auto found = state.find(place.value);
                if (found == state.end()) throw Diagnostic(place.span, "owned move requires a local place");
                if (!found->second) throw Diagnostic(place.span, "use after move of '" + place.value + "'");
                found->second = false;
                semantic.annotate_type(place.span, l001::HirKind::Name, hir_type(place.type),
                                       l001::OwnershipMode::Moved);
            }
            return;
        }
        if (expr.kind == Expr::Kind::Field) {
            if (active) {
                auto root = root_of(expr);
                if (root && active->contains(*root) && active->at(*root))
                    throw Diagnostic(expr.span, "field read overlaps mutable borrow of root '" + *root + "'");
            }
            scan_move_expr(*expr.args[0], state, true, active);
            if (!copy_type(expr.type) && !place_read)
                throw Diagnostic(expr.span, "partial record moves are not supported");
            return;
        }
        if (expr.kind == Expr::Kind::Index) {
            scan_move_expr(*expr.args[0], state, true, active);
            scan_move_expr(*expr.args[1], state, false, active);
            return;
        }
        if (expr.kind == Expr::Kind::If) {
            scan_move_expr(*expr.args[0], state, false, active);
            MoveState yes = state, no = state;
            ActiveBorrows yes_active = active ? *active : ActiveBorrows{};
            ActiveBorrows no_active = yes_active;
            scan_move_expr(*expr.args[1], yes, false, &yes_active);
            scan_move_expr(*expr.args[2], no, false, &no_active);
            state = meet(std::move(yes), no);
            return;
        }
        if (expr.kind == Expr::Kind::Call) {
            ActiveBorrows during = active ? *active : ActiveBorrows{};
            for (const auto& child : expr.args) scan_move_expr(*child, state, false, &during);
            return;
        }
        for (const auto& child : expr.args) scan_move_expr(*child, state, false, active);
    }
    MoveFlow scan_moves(const std::vector<Statement>& statements, MoveState input) {
        MoveFlow result;
        result.fall = std::move(input);
        for (const auto& stmt : statements) {
            if (!result.fall) break;
            MoveFlow step = scan_move_statement(stmt, std::move(*result.fall));
            result.fall = std::move(step.fall);
            result.breaks.insert(result.breaks.end(), std::make_move_iterator(step.breaks.begin()),
                                 std::make_move_iterator(step.breaks.end()));
            result.continues.insert(result.continues.end(),
                                    std::make_move_iterator(step.continues.begin()),
                                    std::make_move_iterator(step.continues.end()));
        }
        return result;
    }
    MoveFlow scan_loop(const Statement& stmt, MoveState initial, bool while_loop) {
        if (!while_loop) {
            scan_move_expr(*stmt.value, initial);
            scan_move_expr(*stmt.end_value, initial);
        }
        MoveState header = initial;
        MoveFlow body;
        MoveState tested;
        for (size_t round = 0; round <= initial.size() + 1; ++round) {
            tested = header;
            if (while_loop) scan_move_expr(*stmt.value, tested);
            body = scan_moves(stmt.children, tested);
            MoveState next = initial;
            if (body.fall) next = meet(std::move(next), project(*body.fall, initial));
            for (const auto& edge : body.continues)
                next = meet(std::move(next), project(edge, initial));
            if (next == header) break;
            header = std::move(next);
        }
        MoveState exit = tested;
        for (const auto& edge : body.breaks)
            exit = meet(std::move(exit), project(edge, initial));
        return {std::move(exit), {}, {}};
    }
    MoveFlow scan_move_statement(const Statement& stmt, MoveState state) {
        switch (stmt.kind) {
        case Statement::Kind::Binding:
            scan_move_expr(*stmt.value, state);
            if (!copy_type(stmt.inferred)) state.emplace(stmt.name, true);
            return {std::move(state), {}, {}};
        case Statement::Kind::Assignment:
            if (stmt.target && (stmt.target->kind == Expr::Kind::Field ||
                                stmt.target->kind == Expr::Kind::Index)) {
                scan_move_expr(*stmt.target, state, true);
                scan_move_expr(*stmt.value, state);
                if (auto root = root_of(*stmt.target))
                    if (auto found = state.find(*root); found != state.end() && !found->second)
                        throw Diagnostic(stmt.target->span,
                            stmt.target->kind == Expr::Kind::Field ?
                            "field assignment target moved during initializer" :
                            "array assignment target moved during initializer");
                return {std::move(state), {}, {}};
            }
            scan_move_expr(*stmt.value, state);
            if (auto found = state.find(stmt.name); found != state.end()) {
                found->second = true;
            }
            return {std::move(state), {}, {}};
        case Statement::Kind::Expression:
            scan_move_expr(*stmt.value, state);
            if (stmt.value->kind == Expr::Kind::Call && stmt.value->value == "panic")
                return {std::nullopt, {}, {}};
            return {std::move(state), {}, {}};
        case Statement::Kind::Return:
            if (stmt.value) scan_move_expr(*stmt.value, state);
            return {std::nullopt, {}, {}};
        case Statement::Kind::Block: {
            MoveFlow nested = scan_moves(stmt.children, state);
            if (nested.fall) nested.fall = project(*nested.fall, state);
            std::vector<MoveState> breaks, continues;
            append_states(breaks, std::move(nested.breaks), state);
            append_states(continues, std::move(nested.continues), state);
            return {std::move(nested.fall), std::move(breaks), std::move(continues)};
        }
        case Statement::Kind::If: {
            scan_move_expr(*stmt.value, state);
            MoveFlow yes = scan_moves(stmt.children, state);
            MoveFlow no = stmt.else_if ? scan_move_statement(*stmt.else_if, state) :
                          stmt.has_else ? scan_moves(stmt.else_children, state) :
                                          MoveFlow{state, {}, {}};
            std::optional<MoveState> fall;
            if (yes.fall && no.fall) fall = meet(project(*yes.fall, state), project(*no.fall, state));
            else if (yes.fall) fall = project(*yes.fall, state);
            else if (no.fall) fall = project(*no.fall, state);
            std::vector<MoveState> breaks, continues;
            append_states(breaks, std::move(yes.breaks), state);
            append_states(breaks, std::move(no.breaks), state);
            append_states(continues, std::move(yes.continues), state);
            append_states(continues, std::move(no.continues), state);
            return {std::move(fall), std::move(breaks), std::move(continues)};
        }
        case Statement::Kind::While: return scan_loop(stmt, std::move(state), true);
        case Statement::Kind::For: return scan_loop(stmt, std::move(state), false);
        case Statement::Kind::Break: return {std::nullopt, {std::move(state)}, {}};
        case Statement::Kind::Continue: return {std::nullopt, {}, {std::move(state)}};
        case Statement::Kind::Match: {
            if (stmt.consuming_match) consume_enum_subject(*stmt.value, state);
            else scan_move_expr(*stmt.value, state);
            std::optional<MoveState> fall;
            std::vector<MoveState> breaks, continues;
            for (const auto& arm : stmt.arms) {
                MoveState arm_state = state;
                for (const auto& binding : arm.pattern_bindings)
                    if (binding.name != "_" && !copy_type(binding.type))
                        arm_state.emplace(binding.name, true);
                MoveFlow branch = scan_moves(arm.children, std::move(arm_state));
                if (branch.fall)
                    fall = fall ? meet(std::move(*fall), project(*branch.fall, state)) :
                                  project(*branch.fall, state);
                append_states(breaks, std::move(branch.breaks), state);
                append_states(continues, std::move(branch.continues), state);
            }
            return {std::move(fall), std::move(breaks), std::move(continues)};
        }
        }
        throw std::logic_error("unknown move-analysis statement");
    }
    static l001::TypeId hir_type(Type type) {
        return type.borrowed ? SemanticModel::intern_type(type_name(type)) :
               type.is_nominal() ? SemanticModel::intern_type(type.record) : l001::scalar_id(type.scalar);
    }
    Type checked_type(l001::TypeId id) const {
        if (auto scalar = l001::scalar_from_id(id)) return *scalar;
        if (id == SemanticModel::intern_type("Text")) return Type("Text", false, true);
        if (auto array = semantic.array_layout(id)) return array_of(checked_type(array->element));
        if (auto record = semantic.record_layout(id)) return Type(record->name);
        if (auto enumeration = semantic.enum_layout(id)) return Type(enumeration->name, true);
        throw std::logic_error("unknown checked type ID");
    }
    bool copy_type(Type type) const {
        if (type.borrowed) return true;
        if (type.is_text()) return false;
        if (type.is_array()) return false;
        if (type.is_record()) return semantic.record_layout(type.record)->copy;
        if (type.is_enum()) return semantic.enum_layout(type.record)->copy;
        return true;
    }
    l001::OwnershipMode ownership_mode(Type type) const {
        return copy_type(type) ? l001::OwnershipMode::Copy : l001::OwnershipMode::Owned;
    }
    void annotate(Expr& expr, l001::HirKind kind, Type type) {
        expr.type = type;
        semantic.annotate_type(expr.span, kind, hir_type(type), ownership_mode(type));
    }
    static void require_expected(Type actual, std::optional<Type> expected, Span at) {
        if (expected && actual != *expected)
            throw Diagnostic(at, "implicit conversion from " + type_name(actual) + " to " +
                                 type_name(*expected) + " is not allowed");
    }
    static bool builtin_variant_name(std::string_view name) {
        return name == "Some" || name == "None" || name == "Ok" || name == "Err";
    }
    const l001::HirEnumLayout* result_layout(Type type) const {
        const auto* layout = type.is_enum() ? semantic.enum_layout(type.record) : nullptr;
        return layout && layout->builtin && layout->variants.size() == 2 &&
               layout->variants[0].name == "Ok" && layout->variants[1].name == "Err" ? layout : nullptr;
    }
    Type builtin_constructor(Expr& expr, std::optional<Type> expected,
                             const Environment& locals, SymbolId owner) {
        if (!expected)
            throw Diagnostic(expr.span, "L001-TYPE-AMBIGUOUS: constructor '" + expr.value +
                                        "' requires a type annotation");
        const auto* layout = expected->is_enum() ? semantic.enum_layout(expected->record) : nullptr;
        if (!layout || !layout->builtin)
            throw Diagnostic(expr.span, "constructor '" + expr.value +
                                        "' requires an expected Option or Result type");
        auto variant = std::find_if(layout->variants.begin(), layout->variants.end(),
            [&](const l001::HirEnumVariant& item) { return item.name == expr.value; });
        if (variant == layout->variants.end())
            throw Diagnostic(expr.span, "constructor '" + expr.value +
                                        "' is not a variant of " + layout->name);
        if (expr.args.size() != variant->payload.size() ||
            (expr.kind == Expr::Kind::Call && expr.args.empty()))
            throw Diagnostic(expr.span, "variant payload arity mismatch for '" + expr.value + "'");
        for (size_t i = 0; i < expr.args.size(); ++i)
            expression(*expr.args[i], checked_type(variant->payload[i]), locals, owner);
        annotate(expr, expr.kind == Expr::Kind::Call ? l001::HirKind::Call : l001::HirKind::Name,
                 *expected);
        return *expected;
    }
    unsigned check_statements(std::vector<Statement>& statements, Environment visible,
                              SymbolId owner, Type result, unsigned loop_depth) {
        unsigned flow = Falls;
        for (auto& stmt : statements) {
            if (!(flow & Falls)) throw Diagnostic(stmt.span, "unreachable statement after return or loop control");
            unsigned outcome = Falls;
            switch (stmt.kind) {
            case Statement::Kind::Binding: {
                if (visible.contains(stmt.name) || constant_declarations.contains(stmt.name))
                    throw Diagnostic(stmt.name_span, "shadowing or duplicate local '" + stmt.name + "'");
                if (!stmt.value) throw Diagnostic(stmt.span, "local initializer required");
                Type actual = expression(*stmt.value, stmt.annotation, visible, owner);
                if (actual.borrowed) throw Diagnostic(stmt.value->span, "borrow cannot escape into a local");
                auto symbol = semantic.binding_symbol(stmt.span);
                if (!symbol) throw Diagnostic(stmt.span, "internal binding resolution error");
                stmt.inferred = actual;
                semantic.annotate_type(stmt.span, l001::HirKind::Binding, hir_type(actual),
                                       ownership_mode(actual));
                visible.emplace(stmt.name, LocalInfo{actual, stmt.mutable_binding, *symbol});
                break;
            }
            case Statement::Kind::Assignment: {
                auto root = root_of(*stmt.target);
                if (!root) throw Diagnostic(stmt.name_span, "assignment target must be a mutable place");
                auto found = visible.find(*root);
                if (found == visible.end() && constant_declarations.contains(stmt.name))
                    throw Diagnostic(stmt.name_span, "cannot assign to immutable constant '" + stmt.name + "'");
                if (found == visible.end())
                    throw Diagnostic(stmt.name_span, "unknown name '" + *root + "'");
                if (!found->second.mutable_binding)
                    throw Diagnostic(stmt.name_span, "cannot assign to immutable '" + *root + "'");
                Type target_type;
                if (stmt.target->kind == Expr::Kind::Name) {
                    semantic.resolve_value_symbol(found->second.symbol, stmt.name_span);
                    target_type = base_type(found->second.type);
                    semantic.annotate_type(stmt.name_span, l001::HirKind::Name,
                                           hir_type(target_type), ownership_mode(target_type));
                } else target_type = expression(*stmt.target, std::nullopt, visible, owner);
                expression(*stmt.value, target_type, visible, owner);
                semantic.annotate_type(stmt.span, l001::HirKind::Assignment,
                                       hir_type(Type::Unit), l001::OwnershipMode::Copy);
                break;
            }
            case Statement::Kind::Expression: {
                Type actual = expression(*stmt.value, std::nullopt, visible, owner);
                if (result_layout(actual))
                    throw Diagnostic(stmt.value->span,
                        "Result value must be handled, propagated, or explicitly discarded");
                semantic.annotate_type(stmt.span, l001::HirKind::ExpressionStatement,
                                       hir_type(Type::Unit), l001::OwnershipMode::Copy);
                if (stmt.value->kind == Expr::Kind::Call && stmt.value->value == "panic") outcome = Returns;
                break;
            }
            case Statement::Kind::Return:
                if (!stmt.value) {
                    if (result != Type::Unit)
                        throw Diagnostic(stmt.span, "return value required for " + type_name(result));
                } else expression(*stmt.value, result, visible, owner);
                semantic.annotate_type(stmt.span, l001::HirKind::Return,
                                       hir_type(result), ownership_mode(result));
                outcome = Returns;
                break;
            case Statement::Kind::Block:
                outcome = check_statements(stmt.children, visible, owner, result, loop_depth);
                break;
            case Statement::Kind::If:
                outcome = check_if(stmt, visible, owner, result, loop_depth);
                break;
            case Statement::Kind::While:
                expression(*stmt.value, Type::Bool, visible, owner);
                check_statements(stmt.children, visible, owner, result, loop_depth + 1);
                semantic.annotate_type(stmt.span, l001::HirKind::While,
                                       hir_type(Type::Unit), l001::OwnershipMode::Copy);
                break;
            case Statement::Kind::For: {
                if (visible.contains(stmt.name) || constant_declarations.contains(stmt.name))
                    throw Diagnostic(stmt.name_span, "shadowing or duplicate local '" + stmt.name + "'");
                auto start_known = known_type(*stmt.value, visible);
                auto end_known = known_type(*stmt.end_value, visible);
                Type iteration = start_known.value_or(end_known.value_or(Type::I64));
                if (!l001::integer_type(iteration))
                    throw Diagnostic(stmt.value->span, "for range endpoints must have integer type");
                expression(*stmt.value, iteration, visible, owner);
                expression(*stmt.end_value, iteration, visible, owner);
                auto symbol = semantic.loop_symbol(stmt.span);
                if (!symbol) throw Diagnostic(stmt.span, "internal loop variable resolution error");
                stmt.inferred = iteration;
                semantic.annotate_type(stmt.span, l001::HirKind::For,
                                       hir_type(iteration), l001::OwnershipMode::Copy);
                auto body_visible = visible;
                body_visible.emplace(stmt.name, LocalInfo{iteration, false, *symbol});
                check_statements(stmt.children, body_visible, owner, result, loop_depth + 1);
                break;
            }
            case Statement::Kind::Break:
                if (!loop_depth) throw Diagnostic(stmt.span, "break outside loop");
                outcome = Breaks;
                break;
            case Statement::Kind::Continue:
                if (!loop_depth) throw Diagnostic(stmt.span, "continue outside loop");
                outcome = Continues;
                break;
            case Statement::Kind::Match: {
                Type subject = expression(*stmt.value, std::nullopt, visible, owner);
                if (subject.is_enum()) {
                    const auto* layout = semantic.enum_layout(subject.record);
                    if (!layout->copy && !stmt.consuming_match)
                        throw Diagnostic(stmt.value->span,
                            "owned enum requires consuming 'match move' extraction");
                    if (!layout->copy && stmt.value->kind == Expr::Kind::Name) {
                        auto found = visible.find(stmt.value->value);
                        if (found != visible.end() && found->second.type.borrowed)
                            throw Diagnostic(stmt.value->span,
                                "owned extraction from a borrowed value is not allowed");
                    }
                    std::set<std::string> patterns;
                    bool wildcard = false;
                    unsigned arms_flow = 0;
                    for (auto& arm : stmt.arms) {
                        if (wildcard || patterns.size() == layout->variants.size())
                            throw Diagnostic(arm.name_span, "unreachable enum match arm");
                        if (arm.name == "_") {
                            wildcard = true;
                            semantic.annotate_pattern(arm.name_span, hir_type(subject), "_");
                            arms_flow |= check_statements(arm.children, visible, owner, result, loop_depth);
                            continue;
                        }
                        const std::string prefix = layout->name + ".";
                        bool qualified = !layout->builtin || layout->name == "NumericError" ||
                                         layout->name == "Utf8Error";
                        if (qualified && !arm.name.starts_with(prefix))
                            throw Diagnostic(arm.name_span, "enum match requires qualified variant of " + layout->name);
                        std::string variant_name = qualified ? arm.name.substr(prefix.size()) : arm.name;
                        auto variant = std::find_if(layout->variants.begin(), layout->variants.end(),
                            [&](const l001::HirEnumVariant& item) { return item.name == variant_name; });
                        if (variant == layout->variants.end())
                            throw Diagnostic(arm.name_span, "unknown variant '" + arm.name + "'");
                        if (!patterns.insert(variant_name).second)
                            throw Diagnostic(arm.name_span, "duplicate match arm '" + arm.name + "'");
                        if (arm.pattern_bindings.size() != variant->payload.size())
                            throw Diagnostic(arm.name_span, "variant pattern payload arity mismatch for '" + arm.name + "'");
                        semantic.annotate_pattern(arm.name_span, hir_type(subject), arm.name);
                        auto arm_visible = visible;
                        for (size_t i = 0; i < arm.pattern_bindings.size(); ++i) {
                            auto& binding = arm.pattern_bindings[i];
                            if (binding.name == "_") {
                                semantic.annotate_pattern(binding.span, variant->payload[i], "_");
                                continue;
                            }
                            if (arm_visible.contains(binding.name) || constant_declarations.contains(binding.name))
                                throw Diagnostic(binding.span, "shadowing or duplicate local '" + binding.name + "'");
                            binding.type = checked_type(variant->payload[i]);
                            SymbolId symbol = semantic.bind_pattern(binding.span, variant->payload[i], binding.name);
                            arm_visible.emplace(binding.name, LocalInfo{binding.type, false, symbol});
                        }
                        arms_flow |= check_statements(arm.children, arm_visible, owner, result, loop_depth);
                    }
                    if (!wildcard && patterns.size() != layout->variants.size())
                        throw Diagnostic(stmt.span, "nonexhaustive enum match for " + layout->name);
                    semantic.annotate_type(stmt.span, l001::HirKind::Match,
                                           hir_type(Type::Unit), l001::OwnershipMode::Copy);
                    outcome = arms_flow;
                    break;
                }
                if (subject != Type::Bool && !l001::integer_type(subject))
                    throw Diagnostic(stmt.value->span, "scalar match requires Bool or integer subject");
                std::set<std::string> patterns;
                bool wildcard = false;
                unsigned arms_flow = 0;
                for (auto& arm : stmt.arms) {
                    if (wildcard) throw Diagnostic(arm.name_span, "unreachable match arm after wildcard");
                    if (subject == Type::Bool && patterns.contains("true") && patterns.contains("false"))
                        throw Diagnostic(arm.name_span, "unreachable match arm after exhaustive Bool patterns");
                    std::string key;
                    if (arm.name == "_") {
                        key = "_";
                        wildcard = true;
                    } else if (subject == Type::Bool) {
                        if (arm.value->kind != Expr::Kind::Bool)
                            throw Diagnostic(arm.name_span, "Bool match requires true, false, or '_'");
                        key = arm.value->value;
                    } else {
                        const Expr* number = arm.value.get();
                        bool negative = number->kind == Expr::Kind::Unary && number->value == "-" &&
                                        number->args.size() == 1;
                        if (negative) number = number->args[0].get();
                        if (number->kind != Expr::Kind::Number)
                            throw Diagnostic(arm.name_span, "integer match requires literal or '_'");
                        uint64_t magnitude = parse_magnitude(*number);
                        uint64_t maximum = l001::integer_literal_max(subject);
                        if (negative && !l001::signed_integer_type(subject))
                            throw Diagnostic(arm.name_span, "negative pattern requires signed integer type");
                        if (magnitude > maximum + (negative ? 1ULL : 0ULL))
                            throw Diagnostic(arm.name_span, "match pattern exceeds " + type_name(subject));
                        key = (negative && magnitude != 0 ? "-" : "") + std::to_string(magnitude);
                    }
                    if (!patterns.insert(key).second)
                        throw Diagnostic(arm.name_span, "duplicate match arm '" + key + "'");
                    semantic.annotate_pattern(arm.name_span, hir_type(subject), key);
                    arms_flow |= check_statements(arm.children, visible, owner, result, loop_depth);
                }
                if (subject == Type::Bool) {
                    if (!wildcard && !(patterns.contains("true") && patterns.contains("false")))
                        throw Diagnostic(stmt.span, "nonexhaustive Bool match");
                } else if (!wildcard) {
                    throw Diagnostic(stmt.span, "integer match requires wildcard arm");
                }
                semantic.annotate_type(stmt.span, l001::HirKind::Match,
                                       hir_type(Type::Unit), l001::OwnershipMode::Copy);
                outcome = arms_flow;
                break;
            }
            }
            flow = (flow & ~Falls) | outcome;
        }
        return flow;
    }
    unsigned check_if(Statement& stmt, Environment visible, SymbolId owner, Type result,
                      unsigned loop_depth) {
        expression(*stmt.value, Type::Bool, visible, owner);
        unsigned yes_flow = check_statements(stmt.children, visible, owner, result, loop_depth);
        unsigned no_flow = Falls;
        if (stmt.else_if) no_flow = check_if(*stmt.else_if, visible, owner, result, loop_depth);
        else if (stmt.has_else)
            no_flow = check_statements(stmt.else_children, visible, owner, result, loop_depth);
        semantic.annotate_type(stmt.span, l001::HirKind::IfStatement,
                               hir_type(Type::Unit), l001::OwnershipMode::Copy);
        return yes_flow | no_flow;
    }
    void restrict_constant(const Expr& expr) const {
        if (expr.kind == Expr::Kind::Call)
            throw Diagnostic(expr.span, "constant expressions cannot call functions");
        if (expr.kind == Expr::Kind::If || expr.kind == Expr::Kind::Text)
            throw Diagnostic(expr.span, "unsupported constant expression");
        for (const auto& child : expr.args) restrict_constant(*child);
    }
    l001::ScalarConstant evaluate_constant(const std::string& name) {
        if (auto found = constant_values.find(name); found != constant_values.end())
            return found->second.second;
        auto [symbol, declaration] = constant_declarations.at(name);
        if (!evaluating_constants.insert(name).second)
            throw Diagnostic(declaration->span, "cyclic constant dependency involving '" + name + "'");
        if (evaluating_constants.size() > 256)
            throw Diagnostic(declaration->span, "constant dependency depth exceeds limit (256)");
        restrict_constant(*declaration->value);
        expression(*declaration->value, declaration->type, {}, symbol);
        auto value = fold_constant(*declaration->value);
        value.type = hir_type(declaration->type);
        semantic.set_constant_value(symbol, value);
        semantic.annotate_type(declaration->span, l001::HirKind::Constant,
                               hir_type(declaration->type), l001::OwnershipMode::Copy);
        constant_values.emplace(name, std::make_pair(symbol, value));
        evaluating_constants.erase(name);
        return value;
    }
    static bool constant_add(int64_t left, int64_t right, int64_t& result) {
        if ((right > 0 && left > INT64_MAX - right) ||
            (right < 0 && left < INT64_MIN - right)) return true;
        result = left + right;
        return false;
    }
    static bool constant_sub(int64_t left, int64_t right, int64_t& result) {
        if ((right < 0 && left > INT64_MAX + right) ||
            (right > 0 && left < INT64_MIN + right)) return true;
        result = left - right;
        return false;
    }
    static bool constant_mul(int64_t left, int64_t right, int64_t& result) {
        auto magnitude = [](int64_t value) -> uint64_t {
            return value < 0 ? static_cast<uint64_t>(-(value + 1)) + 1 :
                               static_cast<uint64_t>(value);
        };
        bool negative = (left < 0) != (right < 0);
        uint64_t a = magnitude(left), b = magnitude(right);
        uint64_t limit = negative ? static_cast<uint64_t>(INT64_MAX) + 1 :
                                    static_cast<uint64_t>(INT64_MAX);
        if (b && a > limit / b) return true;
        uint64_t product = a * b;
        result = negative && product == limit ? INT64_MIN :
                 negative ? -static_cast<int64_t>(product) : static_cast<int64_t>(product);
        return false;
    }
    static bool constant_add(uint64_t left, uint64_t right, uint64_t& result) {
        if (left > UINT64_MAX - right) return true;
        result = left + right;
        return false;
    }
    static bool constant_sub(uint64_t left, uint64_t right, uint64_t& result) {
        if (left < right) return true;
        result = left - right;
        return false;
    }
    static bool constant_mul(uint64_t left, uint64_t right, uint64_t& result) {
        if (right && left > UINT64_MAX / right) return true;
        result = left * right;
        return false;
    }
    static void constant_range(const l001::ScalarConstant& value, Type type, Span at) {
        if (!l001::integer_type(type)) return;
        uint64_t maximum = l001::integer_literal_max(type);
        if (l001::signed_integer_type(type)) {
            int64_t minimum = -static_cast<int64_t>(maximum) - 1;
            if (value.signed_integer < minimum || value.signed_integer > static_cast<int64_t>(maximum))
                throw Diagnostic(at, "constant expression out of range for " + type_name(type));
        } else if (value.unsigned_integer > maximum) {
            throw Diagnostic(at, "constant expression out of range for " + type_name(type));
        }
    }
    l001::ScalarConstant fold_constant(const Expr& expr) {
        Type type = expr.type;
        l001::ScalarConstant result;
        result.type = hir_type(type);
        switch (expr.kind) {
        case Expr::Kind::Number: {
            uint64_t value = parse_magnitude(expr);
            if (l001::signed_integer_type(type)) result.signed_integer = static_cast<int64_t>(value);
            else result.unsigned_integer = value;
            return result;
        }
        case Expr::Kind::Float:
            result.floating = type == Type::F32 ? static_cast<float>(parse_float(expr, type)) :
                                                    static_cast<double>(parse_float(expr, type));
            return result;
        case Expr::Kind::Bool:
            result.boolean = expr.value == "true";
            return result;
        case Expr::Kind::Unit:
            return result;
        case Expr::Kind::Name:
            return evaluate_constant(expr.value);
        case Expr::Kind::Unary: {
            if (expr.min_literal) {
                result.signed_integer = -static_cast<int64_t>(l001::integer_literal_max(type)) - 1;
                return result;
            }
            auto child = fold_constant(*expr.args[0]);
            if (expr.value == "!") result.boolean = !child.boolean;
            else if (expr.value == "~")
                result.unsigned_integer = ~child.unsigned_integer & l001::integer_literal_max(type);
            else if (l001::floating_type(type)) {
                result.floating = type == Type::F32 ? static_cast<float>(-child.floating) : -child.floating;
            } else if (l001::signed_integer_type(type)) {
                uint64_t maximum = l001::integer_literal_max(type);
                int64_t minimum = -static_cast<int64_t>(maximum) - 1;
                if (child.signed_integer == minimum)
                    throw Diagnostic(expr.span, "trapping constant expression: negation overflow");
                result.signed_integer = -child.signed_integer;
            } else {
                if (child.unsigned_integer != 0)
                    throw Diagnostic(expr.span, "trapping constant expression: unsigned underflow");
                result.unsigned_integer = 0;
            }
            return result;
        }
        case Expr::Kind::Binary: {
            auto left = fold_constant(*expr.args[0]);
            if (expr.value == "&&" && !left.boolean) { result.boolean = false; return result; }
            if (expr.value == "||" && left.boolean) { result.boolean = true; return result; }
            auto right = fold_constant(*expr.args[1]);
            if (expr.value == "&&" || expr.value == "||") {
                result.boolean = right.boolean;
                return result;
            }
            Type operand = expr.args[0]->type;
            bool comparison = expr.value == "==" || expr.value == "!=" || expr.value == "<" ||
                              expr.value == "<=" || expr.value == ">" || expr.value == ">=";
            if (comparison) {
                int order = 0;
                if (operand == Type::Bool) {
                    order = left.boolean == right.boolean ? 0 : left.boolean ? 1 : -1;
                } else if (l001::floating_type(operand)) {
                    order = left.floating < right.floating ? -1 : left.floating > right.floating ? 1 : 0;
                } else if (l001::signed_integer_type(operand)) {
                    order = left.signed_integer < right.signed_integer ? -1 :
                            left.signed_integer > right.signed_integer ? 1 : 0;
                } else {
                    order = left.unsigned_integer < right.unsigned_integer ? -1 :
                            left.unsigned_integer > right.unsigned_integer ? 1 : 0;
                }
                result.boolean = expr.value == "==" ? order == 0 : expr.value == "!=" ? order != 0 :
                                 expr.value == "<" ? order < 0 : expr.value == "<=" ? order <= 0 :
                                 expr.value == ">" ? order > 0 : order >= 0;
                return result;
            }
            if (l001::floating_type(type)) {
                if (type == Type::F32) {
                    float a = static_cast<float>(left.floating);
                    float b = static_cast<float>(right.floating);
                    float value = expr.value == "+" ? a + b : expr.value == "-" ? a - b :
                                  expr.value == "*" ? a * b : a / b;
                    result.floating = value;
                } else {
                    result.floating = expr.value == "+" ? left.floating + right.floating :
                                      expr.value == "-" ? left.floating - right.floating :
                                      expr.value == "*" ? left.floating * right.floating :
                                                             left.floating / right.floating;
                }
                if (!std::isfinite(result.floating))
                    throw Diagnostic(expr.span, "constant expression out of range for " + type_name(type));
                return result;
            }
            if (l001::signed_integer_type(type)) {
                int64_t value = 0;
                bool overflow = false;
                if (expr.value == "+") overflow = constant_add(left.signed_integer, right.signed_integer, value);
                else if (expr.value == "-") overflow = constant_sub(left.signed_integer, right.signed_integer, value);
                else if (expr.value == "*") overflow = constant_mul(left.signed_integer, right.signed_integer, value);
                else if (right.signed_integer == 0 ||
                         (left.signed_integer == -static_cast<int64_t>(l001::integer_literal_max(type)) - 1 &&
                          right.signed_integer == -1))
                    overflow = true;
                else if (expr.value == "/") value = left.signed_integer / right.signed_integer;
                else if (expr.value == "%") value = left.signed_integer % right.signed_integer;
                if (overflow) throw Diagnostic(expr.span, "trapping constant expression: integer overflow or division by zero");
                result.signed_integer = value;
            } else {
                uint64_t value = 0;
                bool overflow = false;
                if (expr.value == "+") overflow = constant_add(left.unsigned_integer, right.unsigned_integer, value);
                else if (expr.value == "-") overflow = constant_sub(left.unsigned_integer, right.unsigned_integer, value);
                else if (expr.value == "*") overflow = constant_mul(left.unsigned_integer, right.unsigned_integer, value);
                else if (expr.value == "/" || expr.value == "%") {
                    if (right.unsigned_integer == 0) overflow = true;
                    else value = expr.value == "/" ? left.unsigned_integer / right.unsigned_integer :
                                                      left.unsigned_integer % right.unsigned_integer;
                } else if (expr.value == "&") value = left.unsigned_integer & right.unsigned_integer;
                else if (expr.value == "|") value = left.unsigned_integer | right.unsigned_integer;
                else if (expr.value == "^") value = left.unsigned_integer ^ right.unsigned_integer;
                else if (expr.value == "<<" || expr.value == ">>") {
                    if (right.unsigned_integer >= l001::integer_width(type)) overflow = true;
                    else value = expr.value == "<<" ? left.unsigned_integer << right.unsigned_integer :
                                                       left.unsigned_integer >> right.unsigned_integer;
                    if (expr.value == "<<") value &= l001::integer_literal_max(type);
                }
                if (overflow) throw Diagnostic(expr.span, "trapping constant expression: integer overflow or division by zero");
                result.unsigned_integer = value;
            }
            constant_range(result, type, expr.span);
            return result;
        }
        default:
            throw Diagnostic(expr.span, "unsupported constant expression");
        }
    }
    std::optional<Type> known_type(const Expr& expr, const Environment& locals) const {
        if (expr.kind == Expr::Kind::Record) return Type(expr.value);
        if (expr.kind == Expr::Kind::Variant) {
            auto dot = expr.value.find('.');
            if (dot != std::string::npos) return Type(expr.value.substr(0, dot), true);
        }
        if (expr.kind == Expr::Kind::Field) {
            auto base = known_type(*expr.args[0], locals);
            if (base && base->is_record()) {
                if (auto layout = semantic.record_layout(base->record))
                    for (const auto& field : layout->fields)
                        if (field.name == expr.value) return checked_type(field.type);
            }
        }
        if (expr.kind == Expr::Kind::Index) {
            auto base = known_type(*expr.args[0], locals);
            if (base && base->is_array()) return *base->element;
        }
        if (expr.kind == Expr::Kind::Array && !expr.args.empty()) {
            const Expr& first = *expr.args[0];
            bool float_literal = first.kind == Expr::Kind::Float ||
                (first.kind == Expr::Kind::Unary && first.value == "-" &&
                 first.args[0]->kind == Expr::Kind::Float);
            auto element = float_literal ?
                std::optional<Type>{Type::F64} : known_type(*expr.args[0], locals);
            return array_of(element.value_or(Type::I64));
        }
        if (expr.kind == Expr::Kind::Bool) return Type::Bool;
        if (expr.kind == Expr::Kind::Text) return Type("Text", false, true);
        if (expr.kind == Expr::Kind::Unit) return Type::Unit;
        if (expr.kind == Expr::Kind::Unary && expr.value == "!") return Type::Bool;
        if (expr.kind == Expr::Kind::Binary &&
            (expr.value == "&&" || expr.value == "||" || expr.value == "==" ||
             expr.value == "!=" || expr.value == "<" || expr.value == "<=" ||
             expr.value == ">" || expr.value == ">=")) return Type::Bool;
        if (expr.kind == Expr::Kind::If) {
            auto yes = known_type(*expr.args[1], locals);
            return yes ? yes : known_type(*expr.args[2], locals);
        }
        if (expr.kind == Expr::Kind::Name) {
            auto found = locals.find(expr.value);
            if (found != locals.end()) return base_type(found->second.type);
            auto constant = constant_declarations.find(expr.value);
            if (constant != constant_declarations.end()) return constant->second.second->type;
        }
        if (expr.kind == Expr::Kind::Try) {
            auto source = known_type(*expr.args[0], locals);
            if (source) {
                const auto* layout = result_layout(*source);
                if (layout) return checked_type(layout->variants[0].payload[0]);
            }
        }
        if (expr.kind == Expr::Kind::Call) {
            if (expr.value == "std.discard_result") return Type::Unit;
            if (expr.value == "std.array.len" || expr.value == "std.array.capacity") return Type::USize;
            if (expr.value == "std.array.push" || expr.value == "std.array.reserve" ||
                expr.value == "std.array.sort") return Type::Unit;
            if (expr.value == "std.array.pop" && !expr.args.empty()) {
                const Expr& first = *expr.args[0];
                auto array = known_type(first.kind == Expr::Kind::Unary ? *first.args[0] : first, locals);
                if (array && array->is_array())
                    return Type("Option<" + type_name(*array->element) + ">", true);
            }
            if (expr.value == "std.array.clone" && !expr.args.empty()) {
                const Expr& first = *expr.args[0];
                return known_type(first.kind == Expr::Kind::Unary ? *first.args[0] : first, locals);
            }
            if (expr.value == "std.text.clone" || expr.value == "std.text.concat")
                return Type("Text", false, true);
            if (expr.value == "std.text.equals") return Type::Bool;
            if (expr.value == "std.text.byte_len") return Type::USize;
            if (expr.value == "std.text.from_utf8") return Type("Result<Text,Utf8Error>", true);
            if (expr.value.starts_with("std.console.")) return Type::Unit;
            if (expr.value == "std.process.arg_count") return Type::USize;
            if (expr.value == "std.process.arg") return Type("Option<Text>", true);
            if (expr.value == "std.fs.read_bytes") return Type("Result<Array<U8>,IoError>", true);
            if (expr.value == "std.fs.read_text") return Type("Result<Text,IoError>", true);
            if (expr.value == "std.fs.write_bytes" || expr.value == "std.fs.write_text")
                return Type("Result<Unit,IoError>", true);
            constexpr std::string_view numeric_prefix = "std.num.";
            if (expr.value.starts_with(numeric_prefix)) {
                auto operation = std::string_view(expr.value).substr(numeric_prefix.size());
                if (standard_number_type(operation, "format_", true))
                    return Type("Text", false, true);
                if (auto target = standard_number_type(operation, "parse_"))
                    return numeric_result(*target);
                if (auto target = standard_number_type(operation, "to_"))
                    return numeric_result(*target);
            }
            constexpr std::string_view prefix = "std.num.to_";
            constexpr std::string_view ending = "_or_trap";
            if (expr.value.starts_with(prefix) && expr.value.ends_with(ending)) {
                auto name = std::string_view(expr.value).substr(prefix.size(),
                    expr.value.size() - prefix.size() - ending.size());
                std::string named(name);
                if (!named.empty()) named[0] = static_cast<char>(named[0] - 'a' + 'A');
                if (named == "Usize") named = "USize";
                auto type = l001::scalar_from_name(named);
                if (type && l001::integer_type(*type)) return type;
            }
            auto symbol = semantic.function_symbol(expr.value);
            if (symbol) {
                auto found = functions.find(*symbol);
                if (found != functions.end()) return found->second->result;
            }
        }
        return std::nullopt;
    }
    Type expression(Expr& expr, std::optional<Type> expected, const Environment& locals,
                    SymbolId owner) {
        DepthGuard guard(depth, expr.span);
        switch (expr.kind) {
        case Expr::Kind::Number: {
            Type target = expected.value_or(Type::I64);
            if (!l001::integer_type(target))
                throw Diagnostic(expr.span, "integer literal cannot have type " + type_name(target));
            expr.magnitude = parse_magnitude(expr);
            if (expr.magnitude > l001::integer_literal_max(target))
                throw Diagnostic(expr.span, "literal exceeds " + type_name(target));
            annotate(expr, l001::HirKind::Literal, target);
            return target;
        }
        case Expr::Kind::Float: {
            Type target = expected.value_or(Type::F64);
            if (!l001::floating_type(target))
                throw Diagnostic(expr.span, "floating literal cannot have type " + type_name(target));
            parse_float(expr, target);
            annotate(expr, l001::HirKind::Literal, target);
            return target;
        }
        case Expr::Kind::Text: {
            Type text_type("Text", false, true);
            require_expected(text_type, expected, expr.span);
            semantic.annotate_text_literal(expr.span, expr.value);
            annotate(expr, l001::HirKind::Literal, text_type);
            return text_type;
        }
        case Expr::Kind::Array: {
            Type element;
            if (expected) {
                if (!expected->is_array())
                    throw Diagnostic(expr.span, "array literal requires Array<T> context");
                element = *expected->element;
            } else {
                if (expr.args.empty())
                    throw Diagnostic(expr.span, "L001-TYPE-AMBIGUOUS: empty array requires Array<T> context");
                const Expr& first = *expr.args.front();
                bool float_literal = first.kind == Expr::Kind::Float ||
                    (first.kind == Expr::Kind::Unary && first.value == "-" &&
                     first.args[0]->kind == Expr::Kind::Float);
                element = float_literal ? Type(Type::F64) :
                          known_type(first, locals).value_or(Type::I64);
            }
            if (!copy_type(element))
                throw Diagnostic(expr.span, "Array element type must be Copy; " + type_name(element) + " is owned");
            Type array = array_of(element);
            semantic.register_array(type_name(element), hir_type(element),
                {semantic.file_id(), expr.span, 0, semantic.document_hash(), std::nullopt, {}});
            semantic.mark_enum_copy("Option<" + type_name(element) + ">");
            require_expected(array, expected, expr.span);
            for (auto& item : expr.args) expression(*item, element, locals, owner);
            annotate(expr, l001::HirKind::ArrayExpression, array);
            return array;
        }
        case Expr::Kind::Bool:
            require_expected(Type::Bool, expected, expr.span);
            annotate(expr, l001::HirKind::Literal, Type::Bool);
            return Type::Bool;
        case Expr::Kind::Unit:
            require_expected(Type::Unit, expected, expr.span);
            annotate(expr, l001::HirKind::Literal, Type::Unit);
            return Type::Unit;
        case Expr::Kind::Name: {
            if (builtin_variant_name(expr.value))
                return builtin_constructor(expr, expected, locals, owner);
            auto found = locals.find(expr.value);
            if (found != locals.end()) {
                semantic.resolve_value_symbol(found->second.symbol, expr.span);
                Type actual = found->second.type;
                if (actual.borrowed && (!expected || !expected->borrowed)) actual = base_type(actual);
                if (expected && expected->borrowed && found->second.type.borrowed &&
                    !expected->mutable_borrow && found->second.type.mutable_borrow)
                    actual = *expected;
                require_expected(actual, expected, expr.span);
                annotate(expr, l001::HirKind::Name, actual);
                return actual;
            }
            auto constant = constant_declarations.find(expr.value);
            if (constant == constant_declarations.end())
                throw Diagnostic(expr.span, "unknown name '" + expr.value + "'");
            Type type = constant->second.second->type;
            semantic.resolve_value_symbol(constant->second.first, expr.span);
            require_expected(type, expected, expr.span);
            annotate(expr, l001::HirKind::Name, type);
            return type;
        }
        case Expr::Kind::Record: {
            auto layout = semantic.record_layout(expr.value);
            if (!layout) throw Diagnostic(expr.span, "unknown record type '" + expr.value + "'");
            Type record_type(layout->name);
            require_expected(record_type, expected, expr.span);
            std::set<std::string> supplied;
            for (size_t i = 0; i < expr.args.size(); ++i) {
                const auto& name = expr.field_names[i];
                auto field = std::find_if(layout->fields.begin(), layout->fields.end(),
                    [&](const l001::HirRecordField& candidate) { return candidate.name == name; });
                if (field == layout->fields.end())
                    throw Diagnostic(expr.field_spans[i], "unknown field '" + name + "' in record '" + layout->name + "'");
                if (!supplied.insert(name).second)
                    throw Diagnostic(expr.field_spans[i], "duplicate constructor field '" + name + "'");
                Type field_type = checked_type(field->type);
                expression(*expr.args[i], field_type, locals, owner);
                semantic.annotate_type(expr.field_spans[i], l001::HirKind::Field,
                                       field->type, ownership_mode(field_type));
            }
            for (const auto& field : layout->fields)
                if (!supplied.contains(field.name))
                    throw Diagnostic(expr.span, "missing field '" + field.name + "' in record '" + layout->name + "'");
            annotate(expr, l001::HirKind::RecordExpression, record_type);
            return record_type;
        }
        case Expr::Kind::Variant: {
            auto dot = expr.value.find('.');
            std::string enum_name = expr.value.substr(0, dot);
            std::string variant_name = expr.value.substr(dot + 1);
            const auto* layout = semantic.enum_layout(enum_name);
            if (!layout) throw Diagnostic(expr.span, "unknown enum type '" + enum_name + "'");
            auto variant = std::find_if(layout->variants.begin(), layout->variants.end(),
                [&](const l001::HirEnumVariant& item) { return item.name == variant_name; });
            if (variant == layout->variants.end())
                throw Diagnostic(expr.span, "unknown variant '" + expr.value + "'");
            Type enum_type(enum_name, true);
            require_expected(enum_type, expected, expr.span);
            if (expr.args.size() != variant->payload.size() || (expr.called && expr.args.empty()))
                throw Diagnostic(expr.span, "variant payload arity mismatch for '" + expr.value + "'");
            for (size_t i = 0; i < expr.args.size(); ++i)
                expression(*expr.args[i], checked_type(variant->payload[i]), locals, owner);
            annotate(expr, expr.called ? l001::HirKind::Call : l001::HirKind::FieldAccess, enum_type);
            return enum_type;
        }
        case Expr::Kind::Field: {
            Type base = expression(*expr.args[0], std::nullopt, locals, owner);
            if (!base.is_record()) throw Diagnostic(expr.span, "field access requires a record value");
            auto layout = semantic.record_layout(base.record);
            auto field = std::find_if(layout->fields.begin(), layout->fields.end(),
                [&](const l001::HirRecordField& candidate) { return candidate.name == expr.value; });
            if (field == layout->fields.end())
                throw Diagnostic(expr.span, "unknown field '" + expr.value + "' in record '" + base.record + "'");
            Type field_type = checked_type(field->type);
            require_expected(field_type, expected, expr.span);
            annotate(expr, l001::HirKind::FieldAccess, field_type);
            return field_type;
        }
        case Expr::Kind::Index: {
            Type base = expression(*expr.args[0], std::nullopt, locals, owner);
            if (!base.is_array()) throw Diagnostic(expr.args[0]->span, "indexing requires Array<T>");
            expression(*expr.args[1], Type::USize, locals, owner);
            Type element = *base.element;
            require_expected(element, expected, expr.span);
            annotate(expr, l001::HirKind::Index, element);
            return element;
        }
        case Expr::Kind::Try: {
            Type subject = expression(*expr.args[0], std::nullopt, locals, owner);
            const auto* layout = result_layout(subject);
            if (!layout)
                throw Diagnostic(expr.args[0]->span, "postfix '?' requires Result<T,E>");
            const auto* output = result_layout(current_result);
            if (!output)
                throw Diagnostic(expr.span, "postfix '?' requires a Result-returning function");
            if (layout->variants[1].payload[0] != output->variants[1].payload[0])
                throw Diagnostic(expr.span, "postfix '?' requires the exact same Result error type");
            Type okay = checked_type(layout->variants[0].payload[0]);
            require_expected(okay, expected, expr.span);
            annotate(expr, l001::HirKind::Try, okay);
            return okay;
        }
        case Expr::Kind::Unary: {
            Expr& child = *expr.args[0];
            if (expr.value == "&" || expr.value == "&mut") {
                bool mut = expr.value == "&mut";
                if (!expected || !expected->borrowed)
                    throw Diagnostic(expr.span, "borrow is only allowed as a call argument");
                if (mut != expected->mutable_borrow)
                    throw Diagnostic(expr.span, "borrow mutability does not match parameter");
                if (mut && child.kind != Expr::Kind::Name && child.kind != Expr::Kind::Field)
                    throw Diagnostic(expr.span, "mutable borrow requires an initialized mutable place");
                if (mut && !root_of(child))
                    throw Diagnostic(expr.span, "mutable borrow requires an initialized mutable place");
                if (auto root = root_of(child)) {
                    auto found = locals.find(*root);
                    if (mut && (found == locals.end() || !found->second.mutable_binding))
                        throw Diagnostic(expr.span, "mutable borrow requires an initialized mutable place");
                    if (found != locals.end() && found->second.type.borrowed &&
                        mut && !found->second.type.mutable_borrow)
                        throw Diagnostic(expr.span, "cannot mutably reborrow shared parameter");
                }
                Type actual = expression(child, base_type(*expected), locals, owner);
                Type borrowed = borrow_type(actual, mut);
                annotate(expr, l001::HirKind::Unary, borrowed);
                return borrowed;
            }
            if (expr.value == "move") {
                if (child.kind == Expr::Kind::Field)
                    throw Diagnostic(expr.span, "partial record moves are not supported");
                if (child.kind != Expr::Kind::Name)
                    throw Diagnostic(expr.span, "move requires a local or parameter place");
                Type actual = expression(child, expected, locals, owner);
                annotate(expr, l001::HirKind::Unary, actual);
                return actual;
            }
            if (expr.value == "!") {
                require_expected(Type::Bool, expected, expr.span);
                expression(child, Type::Bool, locals, owner);
                annotate(expr, l001::HirKind::Unary, Type::Bool);
                return Type::Bool;
            }
            Type target = expected.value_or(known_type(child, locals).value_or(
                child.kind == Expr::Kind::Float ? Type::F64 : Type::I64));
            if (expr.value == "~") {
                if (!l001::integer_type(target) || l001::signed_integer_type(target))
                    throw Diagnostic(expr.span, "bitwise complement requires an unsigned integer");
                expression(child, target, locals, owner);
                annotate(expr, l001::HirKind::Unary, target);
                return target;
            }
            if (l001::floating_type(target) && expr.value == "-") {
                expression(child, target, locals, owner);
                annotate(expr, l001::HirKind::Unary, target);
                return target;
            }
            if (!l001::integer_type(target) ||
                (child.kind == Expr::Kind::Number && !l001::signed_integer_type(target)))
                throw Diagnostic(expr.span, "unary '-' requires a signed integer type");
            if (child.kind == Expr::Kind::Number) {
                child.magnitude = parse_magnitude(child);
                uint64_t limit = l001::integer_literal_max(target) + 1;
                if (child.magnitude > limit)
                    throw Diagnostic(expr.span, "negative literal exceeds " + type_name(target));
                child.type = target;
                semantic.annotate_type(child.span, l001::HirKind::Literal, hir_type(target),
                                       l001::OwnershipMode::Copy);
                expr.min_literal = child.magnitude == limit;
                annotate(expr, l001::HirKind::Unary, target);
                return target;
            }
            Type actual = expression(child, target, locals, owner);
            annotate(expr, l001::HirKind::Unary, actual);
            return actual;
        }
        case Expr::Kind::Binary: {
            if (expr.value == "&&" || expr.value == "||") {
                require_expected(Type::Bool, expected, expr.span);
                expression(*expr.args[0], Type::Bool, locals, owner);
                expression(*expr.args[1], Type::Bool, locals, owner);
                annotate(expr, l001::HirKind::Binary, Type::Bool);
                return Type::Bool;
            }
            bool comparison = expr.value == "==" || expr.value == "!=" ||
                              expr.value == "<" || expr.value == "<=" ||
                              expr.value == ">" || expr.value == ">=";
            if (comparison) require_expected(Type::Bool, expected, expr.span);
            std::optional<Type> target = comparison ? std::nullopt : expected;
            if (!target) target = known_type(*expr.args[0], locals);
            if (!target) target = known_type(*expr.args[1], locals);
            Type left = expression(*expr.args[0], target, locals, owner);
            Type right = expression(*expr.args[1], left, locals, owner);
            if (left != right)
                throw Diagnostic(expr.args[1]->span, "operand type is " + type_name(right) +
                                                     "; expected " + type_name(left));
            if (comparison) {
                if (!l001::integer_type(left) && !l001::floating_type(left) &&
                    !(left == Type::Bool && (expr.value == "==" || expr.value == "!=")))
                    throw Diagnostic(expr.span, "comparison requires comparable scalar operands");
                annotate(expr, l001::HirKind::Binary, Type::Bool);
                return Type::Bool;
            }
            if (l001::floating_type(left)) {
                if (expr.value != "+" && expr.value != "-" && expr.value != "*" && expr.value != "/")
                    throw Diagnostic(expr.span, "floating operator is unsupported");
                annotate(expr, l001::HirKind::Binary, left);
                return left;
            }
            if (!l001::integer_type(left))
                throw Diagnostic(expr.span, "arithmetic requires integer operands");
            if ((expr.value == "&" || expr.value == "|" || expr.value == "^" ||
                 expr.value == "<<" || expr.value == ">>") && l001::signed_integer_type(left))
                throw Diagnostic(expr.span, "bitwise and shift operators require unsigned integers");
            annotate(expr, l001::HirKind::Binary, left);
            return left;
        }
        case Expr::Kind::Call: {
            if (builtin_variant_name(expr.value))
                return builtin_constructor(expr, expected, locals, owner);
            if (expr.value == "std.discard_result") {
                if (expr.args.size() != 2 || expr.args[1]->kind != Expr::Kind::Text ||
                    expr.args[1]->value.empty())
                    throw Diagnostic(expr.span,
                        "std.discard_result requires a Result and nonempty quoted reason");
                Type subject = expression(*expr.args[0], std::nullopt, locals, owner);
                if (!result_layout(subject))
                    throw Diagnostic(expr.args[0]->span, "std.discard_result requires Result<T,E>");
                require_expected(Type::Unit, expected, expr.span);
                semantic.annotate_text_literal(expr.args[1]->span, expr.args[1]->value);
                semantic.annotate_intrinsic(expr.span, "result_discard", hir_type(Type::Unit));
                expr.type = Type::Unit;
                return Type::Unit;
            }
            if (expr.value == "panic") {
                if (expr.args.size() != 1 || expr.args[0]->kind != Expr::Kind::Text)
                    throw Diagnostic(expr.span, "panic requires one quoted Text message");
                require_expected(Type::Unit, expected, expr.span);
                semantic.annotate_text_literal(expr.args[0]->span, expr.args[0]->value);
                semantic.annotate_intrinsic(expr.span, "panic", hir_type(Type::Unit));
                expr.type = Type::Unit;
                return Type::Unit;
            }
            constexpr std::string_view array_prefix = "std.array.";
            if (expr.value.starts_with(array_prefix)) {
                std::string operation = expr.value.substr(array_prefix.size());
                bool read = operation == "len" || operation == "capacity" || operation == "clone";
                bool write = operation == "push" || operation == "reserve" ||
                             operation == "pop" || operation == "sort";
                if (!read && !write)
                    throw Diagnostic(expr.span, "unknown Array intrinsic '" + expr.value + "'");
                size_t arity = operation == "push" || operation == "reserve" ? 2U : 1U;
                if (expr.args.size() != arity)
                    throw Diagnostic(expr.span, "Array intrinsic argument count mismatch");
                Expr& first = *expr.args[0];
                Type array = known_type(first.kind == Expr::Kind::Unary ? *first.args[0] : first,
                                        locals).value_or(Type::Unit);
                if (!array.is_array())
                    throw Diagnostic(first.span, "Array intrinsic requires Array<T> argument");
                if (!copy_type(*array.element))
                    throw Diagnostic(first.span, "Array element type must be Copy");
                if (operation == "sort" && *array.element != Type::I64 &&
                    *array.element != Type::U64)
                    throw Diagnostic(first.span, "std.array.sort supports only Array<I64> and Array<U64>");
                expression(first, borrow_type(array, write), locals, owner);
                if (operation == "push") expression(*expr.args[1], *array.element, locals, owner);
                if (operation == "reserve") expression(*expr.args[1], Type::USize, locals, owner);
                Type result = operation == "pop" ?
                              Type("Option<" + type_name(*array.element) + ">", true) :
                              operation == "clone" ? array :
                              read ? Type(Type::USize) : Type(Type::Unit);
                require_expected(result, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "array_" + operation, hir_type(result));
                expr.type = result;
                return result;
            }
            constexpr std::string_view text_prefix = "std.text.";
            if (expr.value.starts_with(text_prefix)) {
                std::string operation = expr.value.substr(text_prefix.size());
                size_t arity = operation == "clone" || operation == "byte_len" ||
                               operation == "from_utf8" ? 1 :
                               operation == "equals" || operation == "concat" ? 2 : 0;
                if (!arity) throw Diagnostic(expr.span, "unknown Text intrinsic '" + expr.value + "'");
                if (expr.args.size() != arity)
                    throw Diagnostic(expr.span, "Text intrinsic argument count mismatch");
                Type text_type("Text", false, true);
                Type bytes_type = array_of(Type(Type::U8));
                for (auto& argument : expr.args)
                    expression(*argument, borrow_type(
                        operation == "from_utf8" ? bytes_type : text_type, false), locals, owner);
                Type result = operation == "from_utf8" ?
                              Type("Result<Text,Utf8Error>", true) :
                              operation == "byte_len" ? Type(Type::USize) :
                              operation == "equals" ? Type(Type::Bool) : text_type;
                require_expected(result, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "text_" + operation, hir_type(result));
                expr.type = result;
                return result;
            }
            constexpr std::string_view console_prefix = "std.console.";
            if (expr.value.starts_with(console_prefix)) {
                std::string operation = expr.value.substr(console_prefix.size());
                bool error_stream = operation.starts_with("eprint_");
                bool standard_stream = operation.starts_with("print_");
                std::string kind = error_stream ? operation.substr(7) :
                                   standard_stream ? operation.substr(6) : std::string();
                if (kind != "i64" && kind != "usize" && kind != "text")
                    throw Diagnostic(expr.span, "unknown console intrinsic '" + expr.value + "'");
                if (expr.args.size() != 1)
                    throw Diagnostic(expr.span, "console intrinsic requires one argument");
                Type input = kind == "i64" ? Type(Type::I64) :
                             kind == "usize" ? Type(Type::USize) :
                             borrow_type(Type("Text", false, true), false);
                expression(*expr.args[0], input, locals, owner);
                require_expected(Type::Unit, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "console_" + operation, hir_type(Type::Unit));
                expr.type = Type::Unit;
                return Type::Unit;
            }
            constexpr std::string_view process_prefix = "std.process.";
            if (expr.value.starts_with(process_prefix)) {
                std::string operation = expr.value.substr(process_prefix.size());
                if (operation != "arg_count" && operation != "arg")
                    throw Diagnostic(expr.span, "unknown process intrinsic '" + expr.value + "'");
                if (expr.args.size() != (operation == "arg" ? 1U : 0U))
                    throw Diagnostic(expr.span, "process intrinsic argument count mismatch");
                if (operation == "arg") expression(*expr.args[0], Type::USize, locals, owner);
                Type result = operation == "arg" ? Type("Option<Text>", true) : Type(Type::USize);
                require_expected(result, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "process_" + operation, hir_type(result));
                expr.type = result;
                return result;
            }
            constexpr std::string_view fs_prefix = "std.fs.";
            if (expr.value.starts_with(fs_prefix)) {
                std::string operation = expr.value.substr(fs_prefix.size());
                bool reading = operation == "read_bytes" || operation == "read_text";
                bool writing = operation == "write_bytes" || operation == "write_text";
                if (!reading && !writing)
                    throw Diagnostic(expr.span, "unknown filesystem intrinsic '" + expr.value + "'");
                if (expr.args.size() != (reading ? 1U : 2U))
                    throw Diagnostic(expr.span, "filesystem intrinsic argument count mismatch");
                Type text_type("Text", false, true);
                expression(*expr.args[0], borrow_type(text_type, false), locals, owner);
                if (writing) {
                    Type payload = operation == "write_bytes" ? array_of(Type(Type::U8)) : text_type;
                    expression(*expr.args[1], borrow_type(payload, false), locals, owner);
                }
                Type result(reading ?
                    (operation == "read_bytes" ? "Result<Array<U8>,IoError>" : "Result<Text,IoError>") :
                    "Result<Unit,IoError>", true);
                require_expected(result, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "fs_" + operation, hir_type(result));
                expr.type = result;
                return result;
            }
            constexpr std::string_view number_prefix = "std.num.";
            if (expr.value.starts_with(number_prefix)) {
                std::string operation = expr.value.substr(number_prefix.size());
                bool wrapping = operation == "wrapping_add" || operation == "wrapping_sub" ||
                                operation == "wrapping_mul";
                constexpr std::string_view conversion_prefix = "to_";
                constexpr std::string_view conversion_suffix = "_or_trap";
                bool conversion = operation.starts_with(conversion_prefix) &&
                                  operation.ends_with(conversion_suffix);
                if (auto target = standard_number_type(operation, "parse_")) {
                    if (expr.args.size() != 1)
                        throw Diagnostic(expr.span, "numeric parser requires one Text argument");
                    expression(*expr.args[0], borrow_type(Type("Text", false, true), false), locals, owner);
                    Type result = numeric_result(*target);
                    require_expected(result, expected, expr.span);
                    semantic.annotate_intrinsic(expr.span, operation, hir_type(result));
                    expr.type = result;
                    return result;
                }
                if (auto target = standard_number_type(operation, "format_", true)) {
                    if (expr.args.size() != 1)
                        throw Diagnostic(expr.span, "numeric formatter requires one argument");
                    expression(*expr.args[0], *target, locals, owner);
                    Type result("Text", false, true);
                    require_expected(result, expected, expr.span);
                    semantic.annotate_intrinsic(expr.span, operation, hir_type(result));
                    expr.type = result;
                    return result;
                }
                if (auto target = standard_number_type(operation, "to_")) {
                    if (expr.args.size() != 1)
                        throw Diagnostic(expr.span, "conversion requires one argument");
                    Type source = expression(*expr.args[0], std::nullopt, locals, owner);
                    if (!l001::integer_type(source) && !l001::floating_type(source))
                        throw Diagnostic(expr.args[0]->span, "conversion requires a numeric value");
                    Type result = numeric_result(*target);
                    require_expected(result, expected, expr.span);
                    semantic.annotate_intrinsic(expr.span, operation, hir_type(result));
                    expr.type = result;
                    return result;
                }
                if (wrapping) {
                    if (expr.args.size() != 2) throw Diagnostic(expr.span, "wrapping intrinsic requires two arguments");
                    std::optional<Type> target = expected;
                    if (!target) target = known_type(*expr.args[0], locals);
                    if (!target) target = known_type(*expr.args[1], locals);
                    Type left = expression(*expr.args[0], target, locals, owner);
                    expression(*expr.args[1], left, locals, owner);
                    if (!l001::integer_type(left)) throw Diagnostic(expr.span, "wrapping intrinsic requires integers");
                    semantic.annotate_intrinsic(expr.span, operation, hir_type(left));
                    expr.type = left;
                    return left;
                }
                if (conversion) {
                    auto target_name = operation.substr(conversion_prefix.size(),
                        operation.size() - conversion_prefix.size() - conversion_suffix.size());
                    if (!target_name.empty()) target_name[0] = static_cast<char>(target_name[0] - 'a' + 'A');
                    if (target_name == "Usize") target_name = "USize";
                    auto target = l001::scalar_from_name(target_name);
                    if (!target || !l001::integer_type(*target))
                        throw Diagnostic(expr.span, "unknown numeric conversion '" + expr.value + "'");
                    if (expr.args.size() != 1) throw Diagnostic(expr.span, "conversion requires one argument");
                    require_expected(*target, expected, expr.span);
                    Type source = expression(*expr.args[0], std::nullopt, locals, owner);
                    if (!l001::integer_type(source) && !l001::floating_type(source))
                        throw Diagnostic(expr.args[0]->span, "conversion requires a numeric value");
                    semantic.annotate_intrinsic(expr.span, operation, hir_type(*target));
                    expr.type = *target;
                    return *target;
                }
                throw Diagnostic(expr.span, "unknown numeric intrinsic '" + expr.value + "'");
            }
            auto symbol = semantic.resolve_function(expr.value, expr.span);
            auto found = symbol ? functions.find(*symbol) : functions.end();
            if (found == functions.end())
                throw Diagnostic(expr.span, "unknown function '" + expr.value + "'");
            const auto& params = found->second->params;
            if (expr.args.size() != params.size()) throw Diagnostic(expr.span, "wrong number of arguments for '" + expr.value + "'");
            for (size_t i = 0; i < params.size(); ++i) {
                if (params[i].type.borrowed &&
                    expr.args[i]->kind != Expr::Kind::Unary &&
                    expr.args[i]->kind != Expr::Kind::Name)
                    throw Diagnostic(expr.args[i]->span, "borrow argument must use '&' or a borrowed parameter");
                Type actual = expression(*expr.args[i], params[i].type, locals, owner);
                if (actual != params[i].type)
                    throw Diagnostic(expr.args[i]->span, "argument type is " + type_name(actual) + "; expected " + type_name(params[i].type));
            }
            require_expected(found->second->result, expected, expr.span);
            annotate(expr, l001::HirKind::Call, found->second->result);
            return found->second->result;
        }
        case Expr::Kind::If: {
            expression(*expr.args[0], Type::Bool, locals, owner);
            std::optional<Type> target = expected;
            if (!target) target = known_type(*expr.args[1], locals);
            if (!target) target = known_type(*expr.args[2], locals);
            Type yes = expression(*expr.args[1], target, locals, owner);
            expression(*expr.args[2], yes, locals, owner);
            annotate(expr, l001::HirKind::IfExpression, yes);
            return yes;
        }
        }
        throw Diagnostic(expr.span, "internal type-checking error");
    }
};

int source_line(const std::string& source, Span span) {
    return 1 + static_cast<int>(std::count(source.begin(), source.begin() + std::min(span.start, source.size()), '\n'));
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw l001::ManifestError("cannot read '" + path.string() + "'");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
void write_file(const std::filesystem::path& path, const std::string& data) {
    if (!path.parent_path().empty()) std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot write '" + path.string() + "'");
    file << data;
    if (!file) throw std::runtime_error("failed while writing '" + path.string() + "'");
}
int process_id() {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}
volatile std::sig_atomic_t cancelled = 0;
void cancel_handler(int) { cancelled = 1; }

struct ProcessResult {
    int status = 0;
    bool timed_out = false;
    bool was_cancelled = false;
    bool stdout_truncated = false;
    bool stderr_truncated = false;
    std::string stdout_text;
    std::string stderr_text;
};

void append_bounded(std::string& target, bool& truncated, const char* data, size_t size,
                    size_t limit) {
    size_t available = target.size() < limit ? limit - target.size() : 0;
    target.append(data, std::min(size, available));
    if (size > available) truncated = true;
}

ProcessResult process(const std::vector<std::string>& arguments, int timeout_ms = 120000,
                      size_t output_limit = 1024 * 1024) {
    if (arguments.empty()) throw std::logic_error("empty subprocess argv");
#ifdef _WIN32
    auto wide = [](const std::string& value) {
        if (value.empty()) return std::wstring{};
        int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                        static_cast<int>(value.size()), nullptr, 0);
        if (count <= 0) throw std::runtime_error("subprocess argument is not UTF-8");
        std::wstring result(static_cast<size_t>(count), L'\0');
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                            static_cast<int>(value.size()), result.data(), count);
        return result;
    };
    auto quote = [](const std::wstring& value) {
        if (!value.empty() && value.find_first_of(L" \t\n\v\"") == std::wstring::npos)
            return value;
        std::wstring result = L"\"";
        size_t slashes = 0;
        for (wchar_t character : value) {
            if (character == L'\\') { ++slashes; continue; }
            if (character == L'"') {
                result.append(slashes * 2 + 1, L'\\');
                result += L'"';
            } else {
                result.append(slashes, L'\\');
                result += character;
            }
            slashes = 0;
        }
        result.append(slashes * 2, L'\\');
        result += L'"';
        return result;
    };
    std::wstring command;
    for (const auto& argument : arguments) {
        if (!command.empty()) command += L' ';
        command += quote(wide(argument));
    }
    struct Handle {
        HANDLE value = nullptr;
        ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    } out_read, out_write, err_read, err_write, job, child_handle, thread_handle;
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    if (!CreatePipe(&out_read.value, &out_write.value, &security, 0) ||
        !CreatePipe(&err_read.value, &err_write.value, &security, 0) ||
        !SetHandleInformation(out_read.value, HANDLE_FLAG_INHERIT, 0) ||
        !SetHandleInformation(err_read.value, HANDLE_FLAG_INHERIT, 0))
        throw std::runtime_error("cannot create subprocess pipes");
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = out_write.value;
    startup.hStdError = err_write.value;
    PROCESS_INFORMATION child{};
    ProcessResult result;
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
                        CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &child)) {
        result.status = 127;
        result.stderr_text = "l001c: tool unavailable: " + arguments[0] +
            ": Windows error " + std::to_string(GetLastError()) + "\n";
        return result;
    }
    child_handle.value = child.hProcess;
    thread_handle.value = child.hThread;
    job.value = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job.value || !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation,
                                                &limits, sizeof(limits)) ||
        !AssignProcessToJobObject(job.value, child_handle.value)) {
        TerminateProcess(child_handle.value, 126);
        throw std::runtime_error("cannot contain subprocess job");
    }
    if (ResumeThread(thread_handle.value) == static_cast<DWORD>(-1)) {
        TerminateJobObject(job.value, 126);
        throw std::runtime_error("cannot start subprocess");
    }
    CloseHandle(out_write.value); out_write.value = nullptr;
    CloseHandle(err_write.value); err_write.value = nullptr;
    auto drain = [&](HANDLE pipe, std::string& target, bool& truncated) {
        char buffer[4096];
        DWORD size = 0;
        while (ReadFile(pipe, buffer, sizeof(buffer), &size, nullptr) && size)
            append_bounded(target, truncated, buffer, size, output_limit);
    };
    std::thread stdout_reader(drain, out_read.value, std::ref(result.stdout_text),
                              std::ref(result.stdout_truncated));
    std::thread stderr_reader(drain, err_read.value, std::ref(result.stderr_text),
                              std::ref(result.stderr_truncated));
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (true) {
        DWORD wait = WaitForSingleObject(child_handle.value, 50);
        if (wait == WAIT_OBJECT_0) break;
        if (wait == WAIT_FAILED) {
            TerminateJobObject(job.value, 126);
            result.status = 126;
            break;
        }
        if (cancelled || std::chrono::steady_clock::now() >= deadline) {
            result.was_cancelled = cancelled != 0;
            result.timed_out = !result.was_cancelled;
            TerminateJobObject(job.value, result.was_cancelled ? 130 : 124);
            WaitForSingleObject(child_handle.value, INFINITE);
            break;
        }
    }
    DWORD exit_code = 0;
    if (!result.was_cancelled && !result.timed_out && result.status == 0 &&
        !GetExitCodeProcess(child_handle.value, &exit_code)) result.status = 126;
    else if (!result.was_cancelled && !result.timed_out && result.status == 0)
        result.status = static_cast<int>(exit_code);
    else if (result.was_cancelled) result.status = 130;
    else if (result.timed_out) result.status = 124;
    CloseHandle(job.value); job.value = nullptr;
    stdout_reader.join();
    stderr_reader.join();
    return result;
#else
    std::array<int, 2> out{-1, -1}, err{-1, -1};
    if (pipe(out.data()) != 0) throw std::runtime_error("cannot create subprocess stdout pipe");
    if (pipe(err.data()) != 0) {
        close(out[0]); close(out[1]);
        throw std::runtime_error("cannot create subprocess stderr pipe");
    }
    pid_t child = fork();
    if (child < 0) {
        close(out[0]); close(out[1]); close(err[0]); close(err[1]);
        throw std::runtime_error("cannot start subprocess");
    }
    if (child == 0) {
        setpgid(0, 0);
        std::signal(SIGINT, SIG_DFL);
        std::signal(SIGTERM, SIG_DFL);
        close(out[0]); close(err[0]);
        dup2(out[1], STDOUT_FILENO); dup2(err[1], STDERR_FILENO);
        close(out[1]); close(err[1]);
        std::vector<char*> argv;
        for (const auto& arg : arguments) argv.push_back(const_cast<char*>(arg.c_str()));
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        dprintf(STDERR_FILENO, "l001c: tool unavailable: %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    setpgid(child, child);
    close(out[1]); close(err[1]);
    fcntl(out[0], F_SETFL, fcntl(out[0], F_GETFL) | O_NONBLOCK);
    fcntl(err[0], F_SETFL, fcntl(err[0], F_GETFL) | O_NONBLOCK);
    ProcessResult result;
    int raw_status = 0;
    bool exited = false;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    auto drain_deadline = deadline;
    bool sent_kill = false;
    while (!exited || out[0] >= 0 || err[0] >= 0) {
        if (!exited) {
            pid_t waited = waitpid(child, &raw_status, WNOHANG);
            if (waited == child) exited = true;
            else if (waited < 0 && errno != EINTR) {
                kill(-child, SIGKILL); close(out[0]); close(err[0]);
                throw std::runtime_error("subprocess wait failed");
            }
        }
        if (!sent_kill && (cancelled || std::chrono::steady_clock::now() >= deadline)) {
            result.was_cancelled = cancelled != 0;
            result.timed_out = !result.was_cancelled;
            kill(-child, SIGKILL);
            sent_kill = true;
            drain_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        }
        if (sent_kill && std::chrono::steady_clock::now() >= drain_deadline) {
            if (out[0] >= 0) { close(out[0]); out[0] = -1; }
            if (err[0] >= 0) { close(err[0]); err[0] = -1; }
        }
        std::array<pollfd, 2> fds{{{out[0], POLLIN, 0}, {err[0], POLLIN, 0}}};
        int ready = poll(fds.data(), fds.size(), 50);
        if (ready < 0 && errno != EINTR) {
            kill(-child, SIGKILL); close(out[0]); close(err[0]);
            while (waitpid(child, &raw_status, 0) < 0 && errno == EINTR) {}
            throw std::runtime_error("subprocess poll failed");
        }
        for (size_t i = 0; i < fds.size(); ++i) {
            int& fd = i == 0 ? out[0] : err[0];
            if (fd < 0 || !(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            char buffer[4096];
            while (true) {
                ssize_t size = read(fd, buffer, sizeof(buffer));
                if (size > 0) {
                    if (i == 0) append_bounded(result.stdout_text, result.stdout_truncated,
                                               buffer, static_cast<size_t>(size), output_limit);
                    else append_bounded(result.stderr_text, result.stderr_truncated,
                                        buffer, static_cast<size_t>(size), output_limit);
                } else if (size == 0) { close(fd); fd = -1; break; }
                else if (errno == EAGAIN || errno == EINTR) break;
                else { close(fd); fd = -1; break; }
            }
        }
    }
    if (!exited) while (waitpid(child, &raw_status, 0) < 0 && errno == EINTR) {}
    result.status = result.was_cancelled ? 130 : result.timed_out ? 124 :
        WIFEXITED(raw_status) ? WEXITSTATUS(raw_status) :
        WIFSIGNALED(raw_status) ? 128 + WTERMSIG(raw_status) : 4;
    return result;
#endif
}

void forward_process_output(const ProcessResult& result, bool log_only = false) {
    (json_diagnostics || log_only ? std::cerr : std::cout) << result.stdout_text;
    std::cerr << result.stderr_text;
    if (result.stdout_truncated) std::cerr << "l001c: child stdout truncated\n";
    if (result.stderr_truncated) std::cerr << "l001c: child stderr truncated\n";
}

std::string json_string(std::string_view value) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string result = "\"";
    for (size_t i = 0; i < value.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(value[i]);
        if (c == '"' || c == '\\') { result += '\\'; result += static_cast<char>(c); }
        else if (c < 0x20) {
            result += "\\u00"; result += digits[c >> 4]; result += digits[c & 15];
        } else if (c < 0x80) result += static_cast<char>(c);
        else {
            size_t width = c >= 0xc2 && c <= 0xdf ? 2 :
                           c >= 0xe0 && c <= 0xef ? 3 :
                           c >= 0xf0 && c <= 0xf4 ? 4 : 0;
            bool valid = width && i + width <= value.size();
            for (size_t j = 1; valid && j < width; ++j)
                valid = (static_cast<unsigned char>(value[i + j]) & 0xc0) == 0x80;
            if (valid && width >= 3) {
                unsigned char second = static_cast<unsigned char>(value[i + 1]);
                valid = !((c == 0xe0 && second < 0xa0) || (c == 0xed && second > 0x9f) ||
                          (c == 0xf0 && second < 0x90) || (c == 0xf4 && second > 0x8f));
            }
            if (valid) { result.append(value.substr(i, width)); i += width - 1; }
            else { result += "\\u00"; result += digits[c >> 4]; result += digits[c & 15]; }
        }
    }
    return result + '"';
}

std::string base64_encode(std::string_view bytes) {
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    result.reserve((bytes.size() + 2) / 3 * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        uint32_t chunk = static_cast<unsigned char>(bytes[i]) << 16;
        if (i + 1 < bytes.size()) chunk |= static_cast<unsigned char>(bytes[i + 1]) << 8;
        if (i + 2 < bytes.size()) chunk |= static_cast<unsigned char>(bytes[i + 2]);
        result += alphabet[(chunk >> 18) & 63];
        result += alphabet[(chunk >> 12) & 63];
        result += i + 1 < bytes.size() ? alphabet[(chunk >> 6) & 63] : '=';
        result += i + 2 < bytes.size() ? alphabet[chunk & 63] : '=';
    }
    return result;
}

std::string json_array(const std::vector<std::string>& values);

std::pair<std::string, std::string> coded_message(std::string_view message,
                                                   std::string_view fallback) {
    if (message.starts_with("L001-")) {
        size_t colon = message.find(':');
        if (colon != std::string_view::npos && colon < 64) {
            std::string code(message.substr(0, colon));
            if (std::all_of(code.begin(), code.end(), [](unsigned char c) {
                return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-';
            })) {
                size_t begin = colon + 1;
                while (begin < message.size() && message[begin] == ' ') ++begin;
                return {code, std::string(message.substr(begin))};
            }
        }
    }
    return {std::string(fallback), std::string(message)};
}

std::pair<size_t, size_t> byte_position(std::string_view source, size_t offset) {
    size_t line = 1, column = 1;
    for (size_t i = 0; i < std::min(offset, source.size()); ++i) {
        if (source[i] == '\n') { ++line; column = 1; }
        else ++column;
    }
    return {line, column};
}

void add_record(std::string category, std::string_view raw_message,
                std::string_view fallback, std::string file = {},
                std::optional<Span> span = {}, std::string_view source = {},
                std::vector<std::string> related = {}) {
    if (!json_diagnostics) return;
    auto [code, message] = coded_message(raw_message, fallback);
    DiagnosticRecord record{std::move(code), std::move(category), std::move(message),
                            std::move(file), span, 0, 0, 0, 0, std::move(related), {}};
    if (span) {
        record.span = Span{std::min(span->start, source.size()), std::min(span->end, source.size())};
        if (record.span->end < record.span->start) record.span->end = record.span->start;
        auto [line, column] = byte_position(source, record.span->start);
        auto [end_line, end_column] = byte_position(source, record.span->end);
        record.line = line; record.column = column;
        record.end_line = end_line; record.end_column = end_column;
    }
    if (record.category == "source") {
        if (record.code.starts_with("L001-EFFECT-"))
            record.suggestions.push_back("Declare the required effect on this function and its callers.");
        else if (record.message.find("unknown name") != std::string::npos ||
                 record.code.starts_with("L001-MOD-"))
            record.suggestions.push_back("Check the name, module path, and required import.");
        else if (record.code.starts_with("L001-SYN-"))
            record.suggestions.push_back("Review syntax at the reported byte span.");
    } else if (record.category == "configuration") {
        record.suggestions.push_back("Check command options and local manifest paths.");
    } else if (record.category == "toolchain") {
        record.suggestions.push_back("Inspect the native toolchain log and retained generated C.");
    }
    diagnostic_records.push_back(std::move(record));
}

void add_source_record(std::string_view raw_message, std::string_view fallback,
                       const std::filesystem::path& input, std::string_view source,
                       Span span, const l001::ModuleBundle* bundle = nullptr) {
    if (!json_diagnostics) return;
    if (fallback == "L001-SRC-001" && !raw_message.starts_with("L001-")) {
        if (raw_message.find("UTF-8") != std::string_view::npos ||
            raw_message.find("source exceeds") != std::string_view::npos)
            fallback = "L001-LEX-001";
        else if (raw_message.find("borrow") != std::string_view::npos ||
                 raw_message.find("move") != std::string_view::npos)
            fallback = "L001-OWN-001";
        else if (raw_message.find("type") != std::string_view::npos ||
                 raw_message.find("literal") != std::string_view::npos ||
                 raw_message.find("conversion") != std::string_view::npos ||
                 raw_message.find("argument") != std::string_view::npos)
            fallback = "L001-TYPE-001";
        else fallback = "L001-CHECK-001";
    }
    if (bundle) {
        if (const auto* origin = bundle->origin_at(span)) {
            const auto& unit = bundle->units.at(origin->module);
            size_t start_delta = std::min(span.start - origin->begin,
                                          origin->original.end - origin->original.start);
            size_t end_delta = std::min(span.end >= origin->begin ? span.end - origin->begin : 0,
                                        origin->original.end - origin->original.start);
            Span original{origin->original.start + start_delta,
                          origin->original.start + std::max(start_delta, end_delta)};
            try { original = bundle->original_span(span); }
            catch (const std::logic_error&) { /* A recovery span can end between linked tokens. */ }
            add_record("source", raw_message, fallback, unit.path.string(),
                       original, unit.source);
            return;
        }
    }
    add_record("source", raw_message, fallback, input.string(), span, source);
}

void print_json_diagnostics(int status) {
    std::cout << "{\"schema_version\":1,\"status\":" << status << ",\"diagnostics\":[";
    for (size_t i = 0; i < diagnostic_records.size(); ++i) {
        if (i) std::cout << ',';
        const auto& record = diagnostic_records[i];
        std::cout << "{\"code\":" << json_string(record.code)
                  << ",\"severity\":\"error\",\"category\":" << json_string(record.category)
                  << ",\"message\":" << json_string(record.message)
                  << ",\"file\":" << (record.file.empty() ? "null" : json_string(record.file))
                  << ",\"span\":";
        if (record.span) {
            std::cout << "{\"start\":" << record.span->start << ",\"end\":" << record.span->end
                      << ",\"line\":" << record.line << ",\"column\":" << record.column
                      << ",\"end_line\":" << record.end_line
                      << ",\"end_column\":" << record.end_column << '}';
        } else std::cout << "null";
        std::cout << ",\"related\":[";
        for (size_t j = 0; j < record.related.size(); ++j) {
            if (j) std::cout << ',';
            std::cout << "{\"message\":" << json_string(record.related[j]) << '}';
        }
        std::cout << "],\"suggestions\":" << json_array(record.suggestions) << '}';
    }
    std::cout << ']';
    if (!emitted_c_json.empty()) std::cout << ",\"generated_c\":" << json_string(emitted_c_json);
    if (!emitted_metadata_json.empty()) std::cout << ",\"symbol_metadata\":" << emitted_metadata_json;
    if (!emitted_hir_json.empty()) std::cout << ",\"generated_hir\":" << json_string(emitted_hir_json);
    if (!emitted_mir_json.empty()) std::cout << ",\"generated_mir\":" << json_string(emitted_mir_json);
    if (!emitted_inspection_json.empty()) std::cout << ",\"inspection\":" << emitted_inspection_json;
    if (!emitted_invalidation_json.empty()) std::cout << ",\"invalidation\":" << emitted_invalidation_json;
    if (has_program_streams)
        std::cout << ",\"program_streams\":{\"stdout_base64\":"
                  << json_string(program_stdout_base64) << ",\"stderr_base64\":"
                  << json_string(program_stderr_base64) << ",\"stdout_truncated\":"
                  << (program_stdout_truncated ? "true" : "false")
                  << ",\"stderr_truncated\":"
                  << (program_stderr_truncated ? "true" : "false") << '}';
    std::cout << "}\n";
}

void write_atomic(const std::filesystem::path& path, const std::string& data) {
    auto partial = std::filesystem::path(path.string() + ".partial-" + std::to_string(process_id()));
    try {
        write_file(partial, data);
        std::filesystem::rename(partial, path);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(partial, ignored);
        throw;
    }
}

std::string json_array(const std::vector<std::string>& values) {
    std::string result = "[";
    for (const auto& value : values) {
        if (result.size() != 1) result += ',';
        result += json_string(value);
    }
    return result + ']';
}

std::filesystem::path manifest_path(const std::filesystem::path& input) {
    if (input.filename() == "l001.toml") return input;
    if (std::filesystem::is_directory(input)) return input / "l001.toml";
    return {};
}

std::string normalized_comment(const l001::Trivia& trivia) {
    std::string text = trivia.text;
    if (!text.empty() && text.back() == '\r') text.pop_back();
    return text;
}

bool same_format_lexemes(const l001::Cst& before, const l001::Cst& after) {
    if (before.lexed.tokens.size() != after.lexed.tokens.size()) return false;
    for (size_t i = 0; i < before.lexed.tokens.size(); ++i) {
        const auto& left = before.lexed.tokens[i];
        const auto& right = after.lexed.tokens[i];
        if (left.kind != right.kind || left.text != right.text) return false;
    }
    std::vector<std::pair<l001::TriviaKind, std::string>> left_comments, right_comments;
    for (const auto& item : before.lexed.trivia)
        if (item.kind != l001::TriviaKind::Whitespace)
            left_comments.emplace_back(item.kind, normalized_comment(item));
    for (const auto& item : after.lexed.trivia)
        if (item.kind != l001::TriviaKind::Whitespace)
            right_comments.emplace_back(item.kind, normalized_comment(item));
    return left_comments == right_comments;
}

int run_formatter(int argc, char** argv) {
    std::filesystem::path input = ".";
    bool input_set = false, check = false;
    for (int i = 2; i < argc; ++i) {
        std::string_view option = argv[i];
        if (option == "--check") check = true;
        else if (!option.empty() && option.front() != '-' && !input_set) {
            input = argv[i]; input_set = true;
        } else {
            if (!json_diagnostics) std::cerr << "l001c: unknown fmt option '" << option << "'\n";
            add_record("configuration", "unknown fmt option '" + std::string(option) + "'", "L001-CLI-001");
            return 2;
        }
    }

    std::vector<std::filesystem::path> paths;
    if (auto manifest = manifest_path(input); !manifest.empty()) {
        auto project = l001::resolve_manifest(manifest);
        for (const auto& entry : std::filesystem::recursive_directory_iterator(project.root / "src")) {
            if (entry.is_regular_file() && !entry.is_symlink() && entry.path().extension() == ".l001")
                paths.push_back(entry.path());
        }
        if (paths.empty()) throw l001::ManifestError("fmt project has no .l001 sources under src/");
    } else if (std::filesystem::is_regular_file(input) && input.extension() == ".l001" &&
               !std::filesystem::is_symlink(input)) {
        paths.push_back(input);
    } else {
        throw l001::ManifestError("fmt requires a .l001 source or manifest project");
    }
    std::sort(paths.begin(), paths.end());

    struct Pending { std::filesystem::path path; std::string formatted; };
    std::vector<Pending> pending;
    for (const auto& path : paths) {
        std::string source = read_file(path);
        try {
            SourceSnapshot snapshot(source, path.string());
            auto syntax = l001::parse_cst(l001::lex(snapshot));
            if (!syntax.errors.empty()) {
                const auto& error = syntax.errors.front();
                throw Diagnostic(error.span, error.code + ": " + error.message);
            }
            std::string formatted = l001::format_cst(snapshot, syntax);
            SourceSnapshot formatted_snapshot(formatted, path.string());
            auto reparsed = l001::parse_cst(l001::lex(formatted_snapshot));
            if (!reparsed.errors.empty() || !same_format_lexemes(syntax, reparsed))
                throw std::logic_error("formatter changed syntax tokens or comments");
            if (formatted != source) pending.push_back({path, std::move(formatted)});
        } catch (const Diagnostic& error) {
            add_source_record(error.what(), "L001-SRC-001", path, source, error.span);
            if (!json_diagnostics) {
                auto [line, column] = byte_position(source, error.span.start);
                std::cerr << path << ":" << line << ":" << column << ": error: " << error.what() << "\n";
            }
            return 1;
        }
    }
    if (check) {
        for (const auto& item : pending) {
            if (!json_diagnostics) std::cerr << "would format " << item.path << "\n";
            add_record("source", "file is not canonically formatted", "L001-FMT-001",
                       item.path.string());
        }
        return pending.empty() ? 0 : 1;
    }
    for (const auto& item : pending) {
        write_atomic(item.path, item.formatted);
        if (!json_diagnostics) std::cout << "formatted " << item.path << "\n";
    }
    return 0;
}

int positive_number(std::string_view text, int maximum, const std::string& flag) {
    int value = 0;
    auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() ||
        value < 1 || value > maximum)
        throw l001::ManifestError("invalid " + flag + " value");
    return value;
}

bool is_msvc_compiler(const std::string& cc) {
#ifdef _WIN32
    auto name = std::filesystem::path(cc).filename().string();
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return name == "cl" || name == "cl.exe";
#else
    (void)cc;
    return false;
#endif
}

ProcessResult compiler_version(const std::string& cc, int timeout_ms, size_t output_limit) {
    auto result = process(is_msvc_compiler(cc) ? std::vector<std::string>{cc, "/?"}
                                                 : std::vector<std::string>{cc, "--version"},
                          timeout_ms, output_limit);
    if (is_msvc_compiler(cc) && result.status == 0) {
        auto banner = [](const std::string& stream) -> std::string {
            auto start = stream.find("Microsoft (R) C/C++ Optimizing Compiler Version");
            if (start == std::string::npos) return {};
            return stream.substr(start, stream.find_first_of("\r\n", start) - start);
        };
        auto version = banner(result.stdout_text);
        if (version.empty()) version = banner(result.stderr_text);
        if (version.empty()) {
            result.status = 127;
            result.stderr_text = "l001c: MSVC version banner missing\n";
        } else result.stdout_text = version + "\n";
    }
    return result;
}

int init_project(const std::string& name) {
    if (name.empty() || !std::isalpha(static_cast<unsigned char>(name.front())) ||
        !std::all_of(name.begin() + 1, name.end(), [](unsigned char c) {
            return std::isalnum(c) || c == '_' || c == '-';
        })) throw l001::ManifestError("invalid project name");
    std::filesystem::path root(name);
    if (!std::filesystem::create_directory(root))
        throw l001::ManifestError("project path already exists: '" + root.string() + "'");
    try {
        std::filesystem::create_directory(root / "src");
        write_file(root / "l001.toml", "[project]\nname = " + json_string(name) +
            "\nlanguage = \"0.1\"\nentry = \"src/main.l001\"\n\n"
            "[build]\ntarget = \"host\"\nprofile = \"debug\"\n");
        std::string module = "pkg_";
        static constexpr char digits[] = "0123456789abcdef";
        for (unsigned char c : name) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
                module += static_cast<char>(c);
            else { module += '_'; module += digits[c >> 4]; module += digits[c & 15]; }
        }
        write_file(root / "src/main.l001", "module " + module + ";\n\nfn main() -> I32 {\n    return 0;\n}\n");
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
        throw;
    }
    (json_diagnostics ? std::cerr : std::cout) << "created " << root << "\n";
    return 0;
}

int doctor(const std::string& cc, int timeout_ms, size_t output_limit) {
    auto version = compiler_version(cc, timeout_ms, output_limit);
    if (version.status != 0) {
        forward_process_output(version);
        if (version.timed_out) std::cerr << "l001c: toolchain discovery timed out\n";
        if (version.was_cancelled) std::cerr << "l001c: toolchain discovery cancelled\n";
        add_record("toolchain", "toolchain discovery failed", "L001-TOOL-001", {}, {}, {},
                   {"compiler: " + cc});
        return version.was_cancelled ? 130 : 3;
    }
    std::filesystem::path probe;
#ifdef _WIN32
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
        auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        probe = std::filesystem::temp_directory_path() /
            ("l001-doctor-" + std::to_string(process_id()) + "-" +
             std::to_string(stamp) + "-" + std::to_string(attempt));
        std::error_code ignored;
        if (std::filesystem::create_directory(probe, ignored)) break;
        if (attempt == 31) throw std::runtime_error("cannot create doctor probe directory");
    }
#else
    std::string probe_template =
        (std::filesystem::temp_directory_path() / "l001-doctor-XXXXXX").string();
    char* created = mkdtemp(probe_template.data());
    if (!created) throw std::runtime_error("cannot create doctor probe directory");
    probe = created;
#endif
    ProcessResult compile;
    try {
        write_file(probe / "probe.c", "int main(void) { return 0; }\n");
        std::vector<std::string> args;
        if (is_msvc_compiler(cc))
            args = {cc, "/nologo", "/std:c17", "/TC", (probe / "probe.c").string(),
                    "/Fo:" + (probe / "probe.obj").string(),
                    "/Fe:" + (probe / "probe.exe").string()};
        else
            args = {cc, "-std=c17", (probe / "probe.c").string(),
                    "-o", (probe / "probe").string()};
        if (!is_msvc_compiler(cc) &&
            std::filesystem::path(cc).filename().string().find("clang") != std::string::npos)
            args.insert(args.begin() + 2, "-fuse-ld=lld");
        compile = process(args, timeout_ms, output_limit);
    } catch (...) {
        std::error_code ignored; std::filesystem::remove_all(probe, ignored); throw;
    }
    std::error_code ignored;
    std::filesystem::remove_all(probe, ignored);
    if (compile.status != 0) {
        forward_process_output(compile);
        if (compile.timed_out) std::cerr << "l001c: SDK probe timed out\n";
        if (compile.was_cancelled) std::cerr << "l001c: SDK probe cancelled\n";
        add_record("toolchain", "C17 SDK probe failed", "L001-TOOL-002", {}, {}, {},
                   {"compiler: " + cc});
        return compile.was_cancelled ? 130 : 3;
    }
    auto line_end = version.stdout_text.find('\n');
    (json_diagnostics ? std::cerr : std::cout) << "host: "
#ifdef _WIN32
              << "Windows"
#else
              << "Linux x86-64 (development target)"
#endif
              << "\ntoolchain: " << version.stdout_text.substr(0, line_end) << "\n"
              << "C17 compile/link: available\n";
    return 0;
}

std::vector<std::filesystem::path> write_module_units(
    const l001::ModuleBundle& bundle, const l001::MirProgram& mir,
    const SourceSnapshot& snapshot, const std::filesystem::path& output) {
    auto sections = l001::emit_mir_c_sections(mir, snapshot, true,
        [&](Span span) { return bundle.original_line(span, snapshot); });
    std::filesystem::path directory = output.string() + ".units";
    write_file(directory / "l001_runtime.h",
        "/* Generated by L001, a RavenFrostStudios project. */\n"
        "#ifndef L001_GENERATED_RUNTIME_H\n#define L001_GENERATED_RUNTIME_H\n" +
        sections.runtime_header + "\n#endif\n");
    write_file(directory / "l001_modules.h",
        "/* Generated by L001, a RavenFrostStudios project. */\n"
        "#ifndef L001_GENERATED_MODULES_H\n#define L001_GENERATED_MODULES_H\n"
        "#include \"l001_runtime.h\"\n" + sections.prototypes + "#endif\n");
    std::map<SymbolId, std::string> definitions;
    for (auto& [symbol, definition] : sections.function_definitions)
        definitions.emplace(symbol, std::move(definition));
    std::map<std::string, std::vector<const l001::MirFunction*>> by_module;
    std::string entry_module;
    for (const auto& function : mir.functions) {
        if (function.external) continue;
        const auto* origin = bundle.origin_at(function.origin.span);
        if (!origin) throw std::logic_error("MIR function has no module source origin");
        by_module[origin->module].push_back(&function);
        if (function.name == "main") {
            if (!entry_module.empty()) throw std::logic_error("multiple linked entry functions");
            entry_module = origin->module;
        }
    }
    if (entry_module.empty()) throw std::logic_error("linked entry function is missing");
    for (const auto& [module, unit] : bundle.units) {
        (void)unit;
        by_module[module];
    }
    std::vector<std::filesystem::path> paths;
    size_t ordinal = 0;
    for (const auto& [module, functions] : by_module) {
        std::ostringstream unit;
        unit << "/* Generated by L001, a RavenFrostStudios project. */\n"
             << "/* Generated L001 C17 unit for module " << module << ". */\n"
             << "#include \"l001_modules.h\"\n";
        for (const auto* function : functions) {
            Span original = bundle.original_span(function->origin.span);
            unit << "/* source bytes " << original.start << ":"
                 << original.end << " */\n";
            unit << definitions.at(function->symbol);
        }
        if (module == entry_module) unit << sections.entry_adapter;
        auto path = module == entry_module ? std::filesystem::path(output.string() + ".c") :
            directory / ("l001_unit_" + std::to_string(ordinal) + ".c");
        write_file(path, unit.str());
        paths.push_back(path);
        ++ordinal;
    }
    return paths;
}

void preflight_checked_syntax(const l001::Cst& cst, const SemanticModel& semantic,
                              bool library = false) {
    std::vector<size_t> parent(cst.nodes.size(), cst.nodes.size());
    for (size_t i = 0; i < cst.nodes.size(); ++i)
        for (size_t child : cst.nodes[i].children) parent[child] = i;
    for (size_t i = 0; i < cst.nodes.size(); ++i) {
        const auto& node = cst.nodes[i];
        bool generic_variant = node.kind == l001::CstKind::Name &&
            (node.detail == "None" || node.detail == "Some" ||
             node.detail == "Ok" || node.detail == "Err");
        if (!generic_variant) continue;
        for (size_t ancestor = parent[i]; ancestor < cst.nodes.size(); ancestor = parent[ancestor]) {
            const auto& enclosing = cst.nodes[ancestor];
            if (enclosing.kind != l001::CstKind::Binding) continue;
            bool annotated = !enclosing.children.empty() &&
                cst.nodes[enclosing.children.front()].kind == l001::CstKind::Type;
            if (!annotated)
                throw Diagnostic(node.span, "L001-TYPE-AMBIGUOUS: value requires a type annotation");
            break;
        }
    }
    for (size_t i = 0; i < cst.nodes.size(); ++i) {
        const auto& syntax = cst.nodes[i];
        bool unsupported = false;
        switch (syntax.kind) {
        case l001::CstKind::Import:
            unsupported = true; break;
        case l001::CstKind::Assignment:
            unsupported = syntax.children.size() != 2 ||
                (cst.nodes[syntax.children.front()].kind != l001::CstKind::Name &&
                 cst.nodes[syntax.children.front()].kind != l001::CstKind::FieldAccess &&
                 cst.nodes[syntax.children.front()].kind != l001::CstKind::Index);
            break;
        case l001::CstKind::Type:
            unsupported = (!l001::scalar_from_name(syntax.detail) &&
                           !semantic.record_layout(syntax.detail) &&
                           !semantic.enum_layout(syntax.detail) &&
                           syntax.detail != "Option" && syntax.detail != "Result" &&
                           syntax.detail != "Text" && syntax.detail != "Array") ||
                          (!syntax.children.empty() && syntax.detail != "Option" &&
                           syntax.detail != "Result" && syntax.detail != "Array");
            break;
        case l001::CstKind::Binary:
            unsupported = syntax.detail != "+" && syntax.detail != "-" &&
                          syntax.detail != "*" && syntax.detail != "/" && syntax.detail != "%" &&
                          syntax.detail != "&" && syntax.detail != "|" && syntax.detail != "^" &&
                          syntax.detail != "<<" && syntax.detail != ">>" &&
                          syntax.detail != "==" && syntax.detail != "!=" &&
                          syntax.detail != "<" && syntax.detail != "<=" &&
                          syntax.detail != ">" && syntax.detail != ">=" &&
                          syntax.detail != "&&" && syntax.detail != "||";
            break;
        case l001::CstKind::Unary: unsupported = syntax.detail != "-" && syntax.detail != "~" &&
                                            syntax.detail != "!" && syntax.detail != "move" &&
                                            syntax.detail != "&" && syntax.detail != "&mut"; break;
        case l001::CstKind::Literal:
            unsupported = cst.lexed.tokens[syntax.token_begin].kind != TokenKind::Integer &&
                          cst.lexed.tokens[syntax.token_begin].kind != TokenKind::Float &&
                          cst.lexed.tokens[syntax.token_begin].kind != TokenKind::Text &&
                          cst.lexed.tokens[syntax.token_begin].text != "true" &&
                          cst.lexed.tokens[syntax.token_begin].text != "false" &&
                          syntax.detail != "unit";
            break;
        case l001::CstKind::Function:
            unsupported = !library && syntax.detail.starts_with("pub "); break;
        default: break;
        }
        if (unsupported) {
            if (syntax.kind == l001::CstKind::Type && syntax.detail == "Text" &&
                parent[i] < cst.nodes.size() && cst.nodes[parent[i]].kind == l001::CstKind::Type &&
                (cst.nodes[parent[i]].detail == "Option" || cst.nodes[parent[i]].detail == "Result"))
                throw Diagnostic(syntax.span,
                    "L001-UNSUPPORTED: owned generic payload requires deferred cleanup");
            throw Diagnostic(syntax.span, std::string("L001-UNSUPPORTED: parsed ") +
                             l001::cst_kind_name(syntax.kind) + " is not implemented in M0");
        }
    }
}

struct CheckedEditProgram {
    SourceSnapshot snapshot;
    l001::Cst syntax;
    SemanticModel semantic;
    l001::MirProgram mir;
    std::optional<l001::ModuleBundle> bundle;
};

CheckedEditProgram check_edit_program(
    const std::filesystem::path& entry,
    const std::map<std::filesystem::path, std::string>* overrides = nullptr,
    const l001::ResolvedManifest* manifest = nullptr, bool library = false) {
    auto bundle = l001::load_module_bundle(entry, overrides, manifest);
    std::string bytes;
    if (bundle) bytes = bundle->source;
    else if (overrides) {
        auto found = overrides->find(entry.lexically_normal());
        bytes = found == overrides->end() ? read_file(entry) : found->second;
    } else bytes = read_file(entry);
    SourceSnapshot snapshot(bytes, bundle ? "<linked modules>" : entry.string());
    auto syntax = l001::parse_cst(l001::lex(snapshot));
    if (!syntax.errors.empty()) {
        const auto& error = syntax.errors.front();
        throw Diagnostic(error.span, error.code + ": " + error.message);
    }
    auto semantic = SemanticModel::build(snapshot, syntax);
    semantic.analyze_effects(syntax);
    preflight_checked_syntax(syntax, semantic, library);
    Program program = M0Parser(syntax.lexed.tokens, semantic).parse();
    Checker(program, semantic).check(library);
    auto mir = l001::lower_m0_mir(semantic, snapshot);
    l001::verify_mir(mir);
    return {std::move(snapshot), std::move(syntax), std::move(semantic),
            std::move(mir), std::move(bundle)};
}

std::string clipped_edit_text(std::string_view bytes, bool& clipped) {
    constexpr size_t limit = 4096;
    if (bytes.size() <= limit) return std::string(bytes);
    size_t end = limit;
    while (end > 0 && (static_cast<unsigned char>(bytes[end]) & 0xc0) == 0x80) --end;
    clipped = true;
    return std::string(bytes.substr(0, end));
}

int run_edit(int argc, char** argv) {
    std::string document, symbol, expected_hash, actual_hash, result_hash, symbol_id;
    std::string status = "error", code, message, old_text, new_text;
    size_t old_start = 0, old_end = 0;
    bool applied = false, diff_available = false, diff_truncated = false;
    std::vector<std::string> rechecked;
    try {
        if (argc < 3 || argc > 6)
            throw l001::EditError("L001-EDIT-001", "usage: l001c edit REQUEST.json [PROJECT] [--json] [--library]");
        std::filesystem::path request_path;
        std::optional<std::filesystem::path> project_path;
        bool library = false;
        for (int i = 2; i < argc; ++i) {
            std::string_view argument = argv[i];
            if (argument == "--json") continue;
            if (argument == "--library") { library = true; continue; }
            if (argument.starts_with("--"))
                throw l001::EditError("L001-EDIT-001", "unknown edit option '" + std::string(argument) + "'");
            if (request_path.empty()) request_path = argument;
            else if (!project_path) project_path = argument;
            else throw l001::EditError("L001-EDIT-001", "too many edit arguments");
        }
        if (request_path.empty())
            throw l001::EditError("L001-EDIT-001", "edit request path is required");
        request_path = std::filesystem::absolute(request_path).lexically_normal();
        auto request = l001::parse_edit_request(read_file(request_path));
        symbol = request.symbol;
        expected_hash = request.expected_hash;
        std::filesystem::path base = request_path.parent_path();
        std::optional<l001::ResolvedManifest> manifest;
        if (project_path) {
            auto path = manifest_path(*project_path);
            if (path.empty())
                throw l001::EditError("L001-EDIT-007", "project must be a manifest or its directory");
            manifest = l001::resolve_manifest(path);
            base = manifest->root;
        }
        std::filesystem::path target = request.document;
        if (target.is_relative()) target = base / target;
        target = std::filesystem::absolute(target).lexically_normal();
        document = target.string();
        if (target.extension() != ".l001" || std::filesystem::is_symlink(target) ||
            !std::filesystem::is_regular_file(target))
            throw l001::EditError("L001-EDIT-007", "document must be an existing regular .l001 file");
        if (std::filesystem::canonical(target) != target)
            throw l001::EditError("L001-EDIT-007", "document path must not traverse a symlink");
        std::filesystem::path entry = target;
        if (!manifest) {
            if (auto source_root = l001::find_source_root(target)) {
                auto found = source_root->parent_path() / "l001.toml";
                if (std::filesystem::is_regular_file(found)) manifest = l001::resolve_manifest(found);
            }
        }
        if (manifest) {
            auto relative = target.lexically_relative(manifest->root);
            if (relative.empty() || *relative.begin() == std::filesystem::path(".."))
                throw l001::EditError("L001-EDIT-007", "document is outside the project root");
            entry = manifest->entry;
        }
        entry = std::filesystem::absolute(entry).lexically_normal();
        std::string disk_bytes = read_file(target);
        SourceSnapshot disk_snapshot(disk_bytes, document);
        actual_hash = l001::module_hash_hex(SemanticModel::fingerprint(disk_snapshot));
        if (actual_hash != expected_hash)
            throw l001::EditError("L001-EDIT-002", "document hash is stale");
        auto original = check_edit_program(entry, nullptr, manifest ? &*manifest : nullptr, library);
        auto metadata = original.bundle
            ? l001::build_project_metadata(*original.bundle, entry, original.snapshot,
                                           original.syntax, original.semantic)
            : l001::build_symbol_metadata(original.snapshot, original.syntax,
                                          original.semantic, true);
        const l001::MetadataSummary* selected = nullptr;
        auto find = [&](const auto& values) {
            for (const auto& item : values)
                if (item.qualified_name == symbol && std::filesystem::path(item.source_file) == target)
                    selected = &item;
        };
        find(metadata.functions);
        find(metadata.types);
        find(metadata.constants);
        if (!selected)
            throw l001::EditError("L001-EDIT-003", "symbol does not resolve to a declaration in document");
        symbol_id = l001::module_hash_hex(selected->symbol.value);
        std::string original_bytes;
        std::string module_name;
        if (original.bundle) {
            for (const auto& [name, unit] : original.bundle->units)
                if (unit.path == target) { original_bytes = unit.source; module_name = name; break; }
            if (module_name.empty())
                throw l001::EditError("L001-EDIT-003", "document is not in the checked module graph");
        } else {
            original_bytes = original.snapshot.bytes();
            module_name = original.semantic.module_name();
        }
        if (original_bytes != disk_bytes)
            throw l001::EditError("L001-EDIT-004", "document changed during resolution");
        if (selected->source_span.end > original_bytes.size())
            throw std::logic_error("checked declaration span exceeds document");
        old_start = selected->source_span.start;
        old_end = selected->source_span.end;
        std::string replacement_source = "module " + module_name + ";\n" + request.replacement;
        SourceSnapshot replacement_snapshot(replacement_source, "<replacement>");
        auto replacement_syntax = l001::parse_cst(l001::lex(replacement_snapshot));
        if (!replacement_syntax.errors.empty())
            throw l001::EditError("L001-EDIT-006", "replacement syntax: " +
                                  replacement_syntax.errors.front().message);
        std::vector<const l001::CstNode*> declarations;
        size_t module_count = 0;
        for (size_t id : replacement_syntax.nodes[replacement_syntax.root].children) {
            const auto& node = replacement_syntax.nodes[id];
            if (node.kind == l001::CstKind::Module) ++module_count;
            else declarations.push_back(&node);
        }
        auto expected_kind = selected->kind == "record" ? l001::CstKind::Record :
            selected->kind == "enum" ? l001::CstKind::Enum :
            selected->kind == "constant" ? l001::CstKind::Constant :
            selected->kind == "extern_function" ? l001::CstKind::ExternFunction :
            l001::CstKind::Function;
        std::string bare = symbol.substr(symbol.rfind('.') + 1);
        if (module_count != 1 || declarations.size() != 1 ||
            declarations.front()->kind != expected_kind ||
            (declarations.front()->detail.starts_with("pub ") ?
             declarations.front()->detail.substr(4) : declarations.front()->detail) != bare)
            throw l001::EditError("L001-EDIT-003", "replacement must be one declaration with the same symbol and kind");
        std::string staged = original_bytes.substr(0, old_start) + request.replacement +
                             original_bytes.substr(old_end);
        bool old_clipped = false, new_clipped = false;
        old_text = clipped_edit_text(std::string_view(original_bytes).substr(old_start, old_end - old_start),
                                     old_clipped);
        new_text = clipped_edit_text(request.replacement, new_clipped);
        diff_truncated = old_clipped || new_clipped;
        diff_available = true;
        std::map<std::filesystem::path, std::string> overrides{{target, staged}};
        auto checked = check_edit_program(entry, &overrides, manifest ? &*manifest : nullptr, library);
        auto updated_metadata = checked.bundle
            ? l001::build_project_metadata(*checked.bundle, entry, checked.snapshot,
                                           checked.syntax, checked.semantic)
            : l001::build_symbol_metadata(checked.snapshot, checked.syntax,
                                          checked.semantic, true);
        bool same_symbol = false;
        for (const auto& item : updated_metadata.functions)
            if (item.qualified_name == symbol && item.symbol == selected->symbol) same_symbol = true;
        for (const auto& item : updated_metadata.types)
            if (item.qualified_name == symbol && item.symbol == selected->symbol) same_symbol = true;
        for (const auto& item : updated_metadata.constants)
            if (item.qualified_name == symbol && item.symbol == selected->symbol) same_symbol = true;
        if (!same_symbol)
            throw l001::EditError("L001-EDIT-003", "edited symbol identity changed");
        std::map<std::filesystem::path, std::string> checked_sources;
        if (original.bundle) {
            for (const auto& [name, unit] : original.bundle->units) {
                rechecked.push_back(name);
                checked_sources.emplace(unit.path, unit.source);
            }
        } else {
            rechecked.push_back(module_name);
            checked_sources.emplace(target, original_bytes);
        }
        result_hash = l001::module_hash_hex(SemanticModel::fingerprint(SourceSnapshot(staged, document)));
        if (request.apply) {
            l001::atomic_compare_replace(target, original_bytes, staged, checked_sources);
            applied = true;
            status = "applied";
        } else status = "preview";
    } catch (const l001::EditError& error) {
        code = error.code;
        message = error.what();
    } catch (const Diagnostic& error) {
        code = "L001-EDIT-006";
        message = std::string("replacement or dependent check failed at byte ") +
                  std::to_string(error.span.start) + ": " + error.what();
    } catch (const l001::ModuleError& error) {
        code = "L001-EDIT-006";
        message = error.what();
    } catch (const std::exception& error) {
        code = "L001-EDIT-005";
        message = error.what();
    }
    edit_response_emitted = true;
    std::cout << "{\"schema_version\":1,\"status\":" << json_string(status)
              << ",\"document\":" << (document.empty() ? "null" : json_string(document))
              << ",\"symbol\":" << (symbol.empty() ? "null" : json_string(symbol))
              << ",\"symbol_id\":" << (symbol_id.empty() ? "null" : json_string(symbol_id))
              << ",\"expected_hash\":" << (expected_hash.empty() ? "null" : json_string(expected_hash))
              << ",\"actual_hash\":" << (actual_hash.empty() ? "null" : json_string(actual_hash))
              << ",\"result_hash\":" << (result_hash.empty() ? "null" : json_string(result_hash))
              << ",\"applied\":" << (applied ? "true" : "false")
              << ",\"diff\":";
    if (diff_available)
        std::cout << "{\"old_start\":" << old_start << ",\"old_end\":" << old_end
                  << ",\"old_text\":" << json_string(old_text)
                  << ",\"new_text\":" << json_string(new_text)
                  << ",\"truncated\":" << (diff_truncated ? "true" : "false") << '}';
    else std::cout << "null";
    std::cout << ",\"rechecked_modules\":" << json_array(rechecked)
              << ",\"diagnostics\":[";
    if (!code.empty()) std::cout << "{\"code\":" << json_string(code)
                                 << ",\"message\":" << json_string(message)
                                 << ",\"span\":null}";
    std::cout << "],\"error\":";
    if (!code.empty()) std::cout << "{\"code\":" << json_string(code)
                                 << ",\"message\":" << json_string(message)
                                 << ",\"span\":null}";
    else std::cout << "null";
    std::cout << "}\n";
    return code.empty() ? 0 : 1;
}

std::optional<l001::InvalidationState> read_invalidation_state(const std::filesystem::path& path) {
    if (!std::filesystem::is_regular_file(path)) return std::nullopt;
    return l001::parse_invalidation_state(read_file(path));
}

std::string invalidation_report_json(const l001::InvalidationState& current,
                                     const l001::InvalidationResult& change,
                                     bool hit, bool semantic_rechecked) {
    auto names = [](const std::set<std::string>& values) {
        return std::vector<std::string>(values.begin(), values.end());
    };
    std::vector<std::string> rechecked;
    if (semantic_rechecked)
        for (const auto& [name, stamp] : current.modules) {
            (void)stamp;
            rechecked.push_back(name);
        }
    std::ostringstream out;
    out << "{\"schema_version\":1,\"cache_key\":" << json_string(current.key)
        << ",\"context_hash\":" << json_string(current.context_hash)
        << ",\"cache_hit\":" << (hit ? "true" : "false")
        << ",\"context_changed\":" << (change.context_changed ? "true" : "false")
        << ",\"changed_modules\":" << json_array(names(change.changed))
        << ",\"interface_changed_modules\":" << json_array(names(change.interface_changed))
        << ",\"body_changed_modules\":" << json_array(names(change.body_changed))
        << ",\"invalidated_modules\":" << json_array(names(change.invalidated))
        << ",\"rechecked_modules\":" << json_array(rechecked)
        << ",\"proof_status\":\"not_reused\"}";
    return out.str();
}

std::string cache_context_base(const l001::ResolvedManifest& manifest, bool release,
                               std::string_view cc) {
    std::ostringstream out;
    out << "l001-cache-context-v1\ncompiler=0.1.0-m1\nbinary="
        << l001::compiler_binary_hash() << "\nruntime=" << l001::runtime_cache_epoch()
        << "\ntarget=" << manifest.target << "\nprofile="
        << (release ? "release" : "debug") << "\ncc=" << cc
        << "\nmanifest=" << manifest.manifest_hash << '\n';
    for (const auto& dependency : manifest.dependencies)
        out << "dependency " << dependency.name << ' ' << dependency.content_hash << '\n';
    for (const auto& native : manifest.native_sources)
        out << "native-source " << native.path << ' ' << native.hash << '\n';
    for (const auto& include : manifest.native_include_dirs)
        out << "native-include " << include.path << ' ' << include.hash << '\n';
    for (const auto& library : manifest.native_libraries)
        out << "native-library " << library.value << ' ' << library.content_hash << '\n';
    return out.str();
}

std::string capabilities_json() {
    static constexpr auto implemented = std::to_array<std::string_view>({
        "single_file_module", "immutable_source_snapshots", "utf8_source_validation",
        "trivia_preserving_lexer", "baseline_token_spellings", "scalar_function_interfaces",
        "expected_type_integer_literals", "local_scalar_inference", "bool_unit_literals",
        "checked_integer_arithmetic", "unsigned_bitwise_and_checked_shifts",
        "named_wrapping_integer_intrinsics", "f32_f64_literals_arithmetic_and_comparisons",
        "trapping_checked_numeric_conversions", "initialized_let_var_bindings",
        "local_assignment_and_lexical_blocks", "control_flow_return_and_reachability_checks",
        "if_else_and_same_type_if_expressions", "short_circuit_bool_mir",
        "ordered_call_arguments", "panic_literal_intrinsic", "while_and_half_open_for_ranges",
        "nearest_loop_break_continue", "loop_mir_block_parameter_joins",
        "exhaustive_bool_and_integer_wildcard_match", "typed_scalar_constant_folding",
        "function_calls", "recursive_function_calls", "named_copy_records",
        "nominal_record_identity", "ordered_record_field_evaluation", "nominal_copy_enums",
        "qualified_variant_construction", "exhaustive_enum_match_with_copy_payload_bindings",
        "tagged_union_enum_c_representation", "copy_option_result_instantiations",
        "expected_type_some_none_ok_err", "owned_sum_cleanup_hooks_reserved",
        "consuming_owned_enum_match", "owned_option_result_payloads",
        "result_question_mark_exact_error_propagation", "explicit_result_discard",
        "length_aware_refcounted_utf8_text", "noncopy_record_classification",
        "explicit_whole_value_moves", "branch_loop_move_availability",
        "nonescaping_parameter_and_call_borrows", "conservative_root_overlap_checks",
        "borrowed_record_field_reads_and_mutation", "mir_owned_moves_and_drop_flags",
        "reverse_scope_and_early_exit_cleanup", "owned_replacement_after_rhs",
        "text_and_record_drop_instrumentation", "text_clone_equality_concat_and_byte_len",
        "checked_utf8_runtime_conversion", "copy_element_arrays", "contextual_array_literals",
        "checked_array_indexing", "array_growth_reserve_clone", "array_index_assignment",
        "array_copy_pop", "i64_u64_in_place_heapsort", "std_text_checked_utf8_conversion",
        "std_console_stdout_stderr_newline", "std_process_argv_option_text",
        "std_fs_byte_text_result_io", "hir_source_identity", "verified_mir",
        "target_specific_mir_aggregate_layouts", "qualified_modules_and_imports",
        "module_private_public_visibility", "deterministic_module_discovery",
        "public_interface_hashes", "transitive_external_effect_checks",
        "hir_ffi_trust_boundaries", "restricted_extern_c_scalar_unit_plain_record_calls",
        "m3_integrated_required_std_modules_io_and_c_ffi", "versioned_json_diagnostics",
        "cst_trivia_preserving_formatter", "versioned_checked_symbol_metadata",
        "checked_symbol_callers_layout_inspection", "checked_function_cost_site_inspection",
        "versioned_preview_and_apply_declaration_replacement",
        "project_scoped_incremental_check_and_native_artifact_cache", "hir_mir_c_emit_kinds",
        "local_effect_cost_summaries", "local_manifest_resolution",
        "cross_package_dependency_source_linking",
        "explicit_library_analysis_mode",
        "opt_in_v2_constant_metadata_inspection_and_edits",
        "deterministic_local_lock_data", "native_input_root_validation",
        "deterministic_c17_module_units", "collision_safe_module_symbols",
        "cross_module_c_prototypes", "std_num_decimal_integer_parsing",
        "std_num_result_numeric_conversions", "std_num_numeric_text_formatting",
        "std_num_typed_numeric_error", "manifest_cli_driver", "bounded_argv_subprocesses",
        "build_and_run_metadata", "native_c17_emission", "text_source_diagnostics",
        "capabilities_json", "reserved_future_commands_and_keywords"
    });
    static constexpr auto unsupported = std::to_array<std::string_view>({
        "general_compile_time_evaluation",
        "implicit_numeric_conversions", "array_owned_elements", "array_float_and_stable_sort",
        "ffi_owned_values_borrows_variadics_callbacks", "contracts", "formal_verification",
        "windows_target", "test_command", "verify_command", "eval_command"
    });
    auto append_list = [](std::ostringstream& out, const auto& values) {
        out << '[';
        for (size_t i = 0; i < values.size(); ++i) {
            if (i) out << ',';
            out << json_string(values[i]);
        }
        out << ']';
    };
    std::ostringstream out;
    out << "{\"schema_version\":1,\"compiler_version\":\"0.1.0-m1\",\"verification\":{"
        << "\"M1\":\"local_gcc_debug_release_passed\","
        << "\"M2\":\"local_gcc_debug_release_matrix_passed_sanitizer_gate_pending\","
        << "\"M2_sanitizer_gate\":\"pending_separate_verifier\","
        << "\"M3\":\"local_gcc_debug_release_integration_passed_parity_pending\","
        << "\"M4\":\"local_gcc_tooling_gate_passed_external_parity_pending\","
        << "\"M5\":\"local_handoff_external_evidence_snapshot_specific\","
        << "\"layout_model\":\"c17-pointer64-align8-v1_local_gcc_only\","
        << "\"clang_lld_parity\":\"not_verified\","
        << "\"clang_lld_gate\":\"consult_snapshot_evidence\","
        << "\"m2_sanitizer_full_gate\":\"consult_snapshot_evidence\","
        << "\"windows_build_gate\":\"consult_snapshot_evidence\","
        << "\"clean_checkout_ci\":\"consult_snapshot_evidence\","
        << "\"agent_provider_benchmark\":\"consult_snapshot_evidence\","
        << "\"runtime_memory_benchmark\":\"consult_snapshot_evidence\","
        << "\"full_baseline\":\"not_implemented\"},\"implemented\":";
    append_list(out, implemented);
    out << ",\"experimental\":[\"gcc_development_backend\"],\"unsupported\":";
    append_list(out, unsupported);
    out << "}\n";
    return out.str();
}

int run(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: l001c <version|capabilities|doctor|init|check|emit|build|run|fmt|inspect|edit> ...\n";
        add_record("configuration", "missing command", "L001-CLI-001");
        return 2;
    }
    std::string command = argv[1];
#ifdef L001_TEST_INJECT_INTERNAL
    if (command == "__test_internal") throw std::logic_error("injected internal diagnostic");
#endif
    if (command == "version") {
        (json_diagnostics ? std::cerr : std::cout)
            << "l001c 0.1.0-m1 (language 0.1; schema 1)\n";
        return 0;
    }
    if (command == "capabilities") {
        if (argc != 3 || std::string_view(argv[2]) != "--json") {
            if (!json_diagnostics) std::cerr << "l001c: capabilities requires --json\n";
            add_record("configuration", "capabilities requires --json", "L001-CLI-001");
            return 2;
        }
        std::cout << capabilities_json();
        edit_response_emitted = true;
        return 0;
    }
    if (command == "test" || command == "verify" || command == "eval") {
        std::string message = "reserved command '" + command + "' is not implemented";
        if (!json_diagnostics) std::cerr << "l001c: " << message << "\n";
        add_record("configuration", message, "L001-UNSUPPORTED-001");
        return 2;
    }
    if (command == "init") {
        if (argc != 3) {
            std::cerr << "l001c: init requires one project name\n";
            add_record("configuration", "init requires one project name", "L001-CLI-001");
            return 2;
        }
        return init_project(argv[2]);
    }
    if (command == "fmt") return run_formatter(argc, argv);
    if (command == "edit") return run_edit(argc, argv);
    if (command == "doctor") {
        std::string cc =
#ifdef _WIN32
            "cl";
#else
            "clang";
#endif
        int timeout_ms = 120000;
        std::optional<std::filesystem::path> project;
        for (int i = 2; i < argc; ++i) {
            std::string option = argv[i];
            if (option == "--cc" && i + 1 < argc) cc = argv[++i];
            else if (option == "--timeout-ms" && i + 1 < argc)
                timeout_ms = positive_number(argv[++i], 600000, option);
            else if (!option.empty() && option.front() != '-' && !project) project = option;
            else {
                std::cerr << "l001c: unknown doctor option '" << option << "'\n";
                add_record("configuration", "unknown doctor option '" + option + "'", "L001-CLI-001");
                return 2;
            }
        }
        std::optional<l001::ResolvedManifest> manifest;
        if (project) {
            auto path = manifest_path(*project);
            if (path.empty()) throw l001::ManifestError("doctor requires a project directory or l001.toml");
            manifest = l001::resolve_manifest(path);
        } else if (std::filesystem::is_regular_file("l001.toml")) {
            manifest = l001::resolve_manifest("l001.toml");
        }
        int status = doctor(cc, timeout_ms, 1024 * 1024);
        if (status == 0 && manifest)
            (json_diagnostics ? std::cerr : std::cout)
                << "project: " << manifest->name << "\n"
                << "target: " << manifest->target << "\n"
                << "profile: " << manifest->profile << "\n";
        return status;
    }
    if (command != "check" && command != "emit" && command != "build" &&
        command != "run" && command != "inspect") {
        std::cerr << "l001c: unsupported command '" << command << "'\n";
        add_record("configuration", "unsupported command '" + command + "'", "L001-CLI-001");
        return 2;
    }
    int cursor = 2;
    std::filesystem::path input = ".";
    bool input_set = false;
    std::optional<l001::InspectionRequest> inspection;
    if (command == "inspect") {
        if (argc < 4) {
            if (!json_diagnostics) std::cerr << "l001c: inspect requires symbol, callers, layout, or cost and a name\n";
            add_record("configuration", "inspect requires a query kind and name", "L001-CLI-001");
            return 2;
        }
        inspection.emplace();
        std::string_view query_kind = argv[2];
        if (query_kind == "symbol") inspection->kind = l001::InspectionKind::Symbol;
        else if (query_kind == "callers") inspection->kind = l001::InspectionKind::Callers;
        else if (query_kind == "layout") inspection->kind = l001::InspectionKind::Layout;
        else if (query_kind == "cost") inspection->kind = l001::InspectionKind::Cost;
        else {
            if (!json_diagnostics) std::cerr << "l001c: unknown inspection kind '" << query_kind << "'\n";
            add_record("configuration", "unknown inspection kind '" + std::string(query_kind) + "'", "L001-CLI-001");
            return 2;
        }
        inspection->query = argv[3];
        cursor = 4;
    } else if (cursor < argc && argv[cursor][0] != '-') {
        input = argv[cursor++];
        input_set = true;
    }
    std::filesystem::path output =
#ifdef _WIN32
        "a.exe";
#else
        "a.out";
#endif
    bool output_set = false;
    std::string cc =
#ifdef _WIN32
        "cl";
#else
        "clang";
#endif
    bool release = false;
    bool library = false;
    bool dump_hir = false;
    bool dump_interfaces = false;
    bool dump_metadata = false;
    int metadata_version = 1;
    bool metadata_version_set = false;
    bool incremental = false;
    bool dump_invalidation = false;
    std::string emit_kind = "c";
    int timeout_ms = 120000;
    size_t output_limit = 1024 * 1024;
    std::vector<std::string> run_args;
    for (int i = cursor; i < argc; ++i) {
        std::string option = argv[i];
        if (option == "--" && command == "run") {
            for (++i; i < argc; ++i) run_args.emplace_back(argv[i]);
            break;
        }
        if (option == "-o" && i + 1 < argc) { output = argv[++i]; output_set = true; }
        else if (option == "--cc" && i + 1 < argc) cc = argv[++i];
        else if (option == "--release") release = true;
        else if (option == "--library") library = true;
        else if (option == "--dump-hir" && command == "check") dump_hir = true;
        else if (option == "--dump-interfaces" && command == "check") dump_interfaces = true;
        else if (option == "--dump-metadata" && command == "check") dump_metadata = true;
        else if (option == "--metadata-version") {
            if (i + 1 >= argc || (std::string_view(argv[i + 1]) != "1" &&
                                  std::string_view(argv[i + 1]) != "2")) {
                add_record("configuration", "--metadata-version requires 1 or 2", "L001-CLI-001");
                if (!json_diagnostics) std::cerr << "l001c: --metadata-version requires 1 or 2\n";
                return 2;
            }
            metadata_version = argv[++i][0] - '0';
            metadata_version_set = true;
        }
        else if (option == "--incremental" &&
                 (command == "check" || command == "build" || command == "run")) incremental = true;
        else if (option == "--dump-invalidation" &&
                 (command == "check" || command == "build")) dump_invalidation = true;
        else if (option == "--kind" && command == "emit" && i + 1 < argc) emit_kind = argv[++i];
        else if (option == "--json" && inspection) { }
        else if (option == "--body" && inspection) inspection->include_body = true;
        else if (option == "--depth" && inspection && i + 1 < argc) {
            std::string_view value = argv[++i];
            unsigned parsed = 0;
            auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), parsed);
            if (error != std::errc{} || end != value.data() + value.size() || parsed > 3)
                throw l001::ManifestError("--depth requires an integer from 0 to 3");
            inspection->depth = parsed;
        }
        else if (option == "--max-items" && inspection && i + 1 < argc)
            inspection->max_items = positive_number(argv[++i], 16, option);
        else if (option == "--max-body-bytes" && inspection && i + 1 < argc)
            inspection->max_body_bytes = positive_number(argv[++i], 65536, option);
        else if (inspection && !option.empty() && option.front() != '-' && !input_set) {
            input = option; input_set = true;
        }
        else if (option == "--timeout-ms" && i + 1 < argc)
            timeout_ms = positive_number(argv[++i], 600000, option);
        else if (option == "--max-output-bytes" && i + 1 < argc)
            output_limit = static_cast<size_t>(positive_number(argv[++i], 16 * 1024 * 1024, option));
        else {
            std::cerr << "l001c: unknown option '" << option << "'\n";
            add_record("configuration", "unknown option '" + option + "'", "L001-CLI-001");
            return 2;
        }
    }
    if (metadata_version_set && !inspection && !(command == "check" && dump_metadata)) {
        add_record("configuration", "--metadata-version requires check --dump-metadata or inspect",
                   "L001-CLI-001");
        if (!json_diagnostics)
            std::cerr << "l001c: --metadata-version requires check --dump-metadata or inspect\n";
        return 2;
    }
    if (inspection) inspection->metadata_version = metadata_version;
    if (command == "emit" && emit_kind != "hir" && emit_kind != "mir" && emit_kind != "c") {
        if (!json_diagnostics) std::cerr << "l001c: --kind requires hir, mir, or c\n";
        add_record("configuration", "--kind requires hir, mir, or c", "L001-CLI-001");
        return 2;
    }
    if (library && command != "check" && command != "inspect" &&
        !(command == "emit" && (emit_kind == "hir" || emit_kind == "mir"))) {
        const std::string message = "--library supports check, inspect, edit, and emit --kind hir|mir only; native library emission is unsupported";
        if (!json_diagnostics) std::cerr << "l001c: " << message << '\n';
        add_record("configuration", message, "L001-CLI-001");
        return 2;
    }
    if (dump_metadata && (dump_hir || dump_interfaces)) {
        if (!json_diagnostics) std::cerr << "l001c: --dump-metadata must be used alone\n";
        add_record("configuration", "--dump-metadata must be used alone", "L001-CLI-001");
        return 2;
    }
    if (dump_invalidation && (!incremental || dump_metadata || dump_hir || dump_interfaces)) {
        add_record("configuration", "--dump-invalidation requires --incremental and no other dump option",
                   "L001-CLI-001");
        return 2;
    }
    std::optional<l001::ResolvedManifest> manifest;
    if (auto path = manifest_path(input); !path.empty()) {
        manifest = l001::resolve_manifest(path);
        input = manifest->entry;
        if (!output_set) output = manifest->root / "build" /
            (release || manifest->profile == "release" ? "release" : "debug") / manifest->name;
        if (manifest->profile == "release") release = true;
    }
    if (command == "run" && !manifest) {
        std::cerr << "l001c: run requires a manifest project\n";
        add_record("configuration", "run requires a manifest project", "L001-CLI-001");
        return 2;
    }
    if (incremental && !manifest) {
        add_record("configuration", "--incremental requires a manifest project", "L001-CLI-001");
        if (!json_diagnostics) std::cerr << "l001c: --incremental requires a manifest project\n";
        return 2;
    }
    std::string source = read_file(input);
    std::optional<l001::ModuleBundle> module_bundle;
    std::optional<l001::InvalidationState> check_cache_state;
    l001::InvalidationResult check_changes;
    std::filesystem::path cache_root;
    try {
        module_bundle = l001::load_module_bundle(input, nullptr, manifest ? &*manifest : nullptr);
        if (module_bundle) source = module_bundle->source;
        if (incremental) {
            if (!module_bundle)
                throw l001::ManifestError("incremental mode requires an entry under src/");
            cache_root = manifest->root / "build" / ".l001-cache";
            if (command == "check") {
                auto context = cache_context_base(*manifest, release, cc) +
                    (library ? "mode=check-library\n" : "mode=check\n");
                check_cache_state = l001::capture_invalidation_state(*module_bundle, context);
                auto previous = read_invalidation_state(cache_root / "check-state-v1.txt");
                check_changes = l001::compare_invalidation(previous, *check_cache_state);
                auto marker = cache_root / "check" / (check_cache_state->key + ".ok");
                bool hit = previous && previous->key == check_cache_state->key &&
                    std::filesystem::is_regular_file(marker) &&
                    read_file(marker) == "l001-check-success-v1\n" + check_cache_state->key + "\n";
                if (hit && !dump_hir && !dump_interfaces && !dump_metadata) {
                    if (dump_invalidation) {
                        auto report = invalidation_report_json(*check_cache_state, check_changes, true, false);
                        if (json_diagnostics) emitted_invalidation_json = std::move(report);
                        else std::cout << report << '\n';
                    }
                    return 0;
                }
            }
        }
        SourceSnapshot snapshot(source, module_bundle ? "<linked modules>" : input.string());
        auto lexed = l001::lex(snapshot);
        auto cst = l001::parse_cst(std::move(lexed));
        if (!cst.errors.empty()) {
            for (const auto& error : cst.errors) {
                add_source_record(error.message, error.code, input, source, error.span,
                                  module_bundle ? &*module_bundle : nullptr);
                if (module_bundle) {
                    if (!json_diagnostics) std::cerr << module_bundle->diagnostic(error.span,
                        "[" + error.code + "]: " + error.message) << "\n";
                    continue;
                }
                size_t line = static_cast<size_t>(source_line(source, error.span));
                size_t line_start = error.span.start == 0 ? 0 : source.rfind('\n', error.span.start - 1);
                if (line_start == std::string::npos) line_start = 0; else ++line_start;
                if (!json_diagnostics)
                    std::cerr << input << ":" << line << ":" << (error.span.start - line_start + 1)
                              << ": error [" << error.code << "]: " << error.message << "\n";
            }
            return 1;
        }
        auto semantic = SemanticModel::build(snapshot, cst);
        semantic.analyze_effects(cst);
        preflight_checked_syntax(cst, semantic, library);
        Program program = M0Parser(cst.lexed.tokens, semantic).parse();
        Checker(program, semantic).check(library);
        auto mir = l001::lower_m0_mir(semantic, snapshot);
        l001::verify_mir(mir);
        if (inspection) {
            auto metadata = module_bundle
                ? l001::build_project_metadata(*module_bundle, input, snapshot, cst, semantic)
                : l001::build_symbol_metadata(snapshot, cst, semantic, true);
            auto result = l001::inspect_checked(*inspection, metadata, snapshot, cst, semantic,
                                                mir, module_bundle ? &*module_bundle : nullptr);
            if (json_diagnostics) emitted_inspection_json = result.json;
            else std::cout << result.json;
            if (result.status)
                add_record("source", result.message, result.code);
            return result.status;
        }
        if (command == "check") {
            if (dump_metadata) {
                auto metadata = module_bundle
                    ? l001::build_project_metadata(*module_bundle, input, snapshot, cst, semantic)
                    : l001::build_symbol_metadata(snapshot, cst, semantic, true);
                if (json_diagnostics) emitted_metadata_json = metadata.to_json(metadata_version);
                else std::cout << metadata.to_json(metadata_version);
            }
            if (dump_hir) (json_diagnostics ? std::cerr : std::cout) << semantic.dump();
            if (dump_interfaces && module_bundle)
                for (const auto& [name, hash] : module_bundle->interfaces)
                    (json_diagnostics ? std::cerr : std::cout)
                        << "module " << name << " interface=" << l001::module_hash_hex(hash) << "\n";
            if (check_cache_state) {
                auto marker = cache_root / "check" / (check_cache_state->key + ".ok");
                write_atomic(marker, "l001-check-success-v1\n" + check_cache_state->key + "\n");
                write_atomic(cache_root / "check-state-v1.txt",
                             l001::serialize_invalidation_state(*check_cache_state));
                if (dump_invalidation) {
                    auto report = invalidation_report_json(*check_cache_state, check_changes, false, true);
                    if (json_diagnostics) emitted_invalidation_json = std::move(report);
                    else std::cout << report << '\n';
                }
            }
            return 0;
        }
        if (command == "emit") {
            if (emit_kind == "hir") {
                auto generated = "l001-hir-v1\n" + semantic.dump();
                if (json_diagnostics) emitted_hir_json = std::move(generated);
                else std::cout << generated;
            } else if (emit_kind == "mir") {
                auto generated = l001::dump_mir(mir);
                if (json_diagnostics) emitted_mir_json = std::move(generated);
                else std::cout << generated;
            } else {
                auto generated = l001::emit_mir_c(mir, snapshot);
                if (json_diagnostics) emitted_c_json = std::move(generated);
                else std::cout << generated;
            }
            return 0;
        }
        std::vector<std::filesystem::path> c_paths;
        std::filesystem::path c_path = output.string() + ".c";
        if (module_bundle) c_paths = write_module_units(*module_bundle, mir, snapshot, output);
        else {
            write_file(c_path, l001::emit_mir_c(mir, snapshot));
            c_paths.push_back(c_path);
        }
        bool msvc = is_msvc_compiler(cc);
        std::vector<std::string> args = msvc
            ? std::vector<std::string>{cc, "/nologo", "/std:c17", "/TC",
                                       release ? "/O2" : "/Od", "/fp:strict"}
            : std::vector<std::string>{cc, "-std=c17", release ? "-O2" : "-O0",
                                       "-fno-fast-math", "-fno-unsafe-math-optimizations",
                                       "-ffp-contract=off"};
        if (module_bundle) {
            if (msvc) args.push_back("/I" + output.string() + ".units");
            else { args.push_back("-I"); args.push_back(output.string() + ".units"); }
        }
        for (const auto& path : c_paths) args.push_back(path.string());
        if (manifest) {
            const auto packages = l001::manifest_packages(*manifest);
            for (const auto* package : packages) {
                for (const auto& native : package->native_sources)
                    args.push_back((package->root / native.path).string());
                for (const auto& include : package->native_include_dirs) {
                    auto path = (package->root / include.path).string();
                    if (msvc) args.push_back("/I" + path);
                    else { args.push_back("-I"); args.push_back(std::move(path)); }
                }
            }
            for (const auto* package : packages)
                for (const auto& library : package->native_libraries)
                    args.push_back(library.local_file ? (package->root / library.value).string() :
                                   msvc ? library.value + ".lib" : "-l" + library.value);
        }
        std::filesystem::path partial = output.string() + ".partial-" +
            std::to_string(process_id()) + (msvc ? ".exe" : "");
        if (msvc) {
            std::filesystem::path objects = output.string() + ".objects";
            std::filesystem::create_directories(objects);
            args.push_back("/Fo:" + objects.string() + std::string(1, std::filesystem::path::preferred_separator));
            args.push_back("/Fe:" + partial.string());
            std::filesystem::path utf8_manifest = output.string() + ".utf8.manifest";
            write_file(utf8_manifest,
                "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                "<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\" manifestVersion=\"1.0\">"
                "<application xmlns=\"urn:schemas-microsoft-com:asm.v3\"><windowsSettings>"
                "<activeCodePage xmlns=\"http://schemas.microsoft.com/SMI/2019/WindowsSettings\">"
                "UTF-8</activeCodePage></windowsSettings></application></assembly>\n");
            args.push_back("/link");
            args.push_back("/MANIFEST:EMBED");
            args.push_back("/MANIFESTINPUT:" + utf8_manifest.string());
        }
        else { args.push_back("-o"); args.push_back(partial.string()); }
        if (!msvc && std::filesystem::path(cc).filename().string().find("clang") != std::string::npos)
            args.insert(args.begin() + 3, "-fuse-ld=lld");
        auto version = compiler_version(cc, timeout_ms, output_limit);
        if (version.status != 0 || version.stdout_text.empty()) {
            forward_process_output(version);
            if (version.timed_out) std::cerr << "l001c: native toolchain timed out\n";
            if (version.was_cancelled) std::cerr << "l001c: native toolchain cancelled\n";
            std::cerr << "l001c: native toolchain failed; generated C: " << c_path;
            if (module_bundle) std::cerr << ", " << output.string() << ".units";
            std::cerr << "\n";
            add_record("toolchain", "native toolchain unavailable or timed out", "L001-TOOL-001",
                       {}, {}, {}, {"generated C: " + c_path.string()});
            return version.was_cancelled ? 130 : 3;
        }
        std::string compiler_version = version.stdout_text.substr(0, version.stdout_text.find('\n'));
        std::optional<l001::InvalidationState> build_cache_state;
        l001::InvalidationResult build_changes;
        std::filesystem::path cached_binary;
        bool build_hit = false;
        std::string cached_bytes;
        if (incremental) {
            std::string context = cache_context_base(*manifest, release, cc) + "mode=build\n";
            context += "backend_version=" + compiler_version + "\n";
            context += "output=" + std::filesystem::absolute(output).lexically_normal().string() + "\n";
            auto runtime_path = output.string() + ".units/l001_runtime.h";
            context += "runtime_header=" + l001::cache_hash("l001-runtime-header-v1",
                                                               read_file(runtime_path)) + "\n";
            for (size_t i = 0; i + 1 < args.size(); ++i)
                context += "arg=" + std::to_string(args[i].size()) + ":" + args[i] + "\n";
            build_cache_state = l001::capture_invalidation_state(*module_bundle, context);
            auto previous = read_invalidation_state(cache_root / "build-state-v1.txt");
            build_changes = l001::compare_invalidation(previous, *build_cache_state);
            cached_binary = cache_root / "build" / (build_cache_state->key + ".bin");
            auto digest = std::filesystem::path(cached_binary.string() + ".hash");
            if (previous && previous->key == build_cache_state->key &&
                std::filesystem::is_regular_file(cached_binary) &&
                std::filesystem::is_regular_file(digest)) {
                cached_bytes = read_file(cached_binary);
                build_hit = read_file(digest) ==
                    l001::cache_hash("l001-cached-binary-v1", cached_bytes) + "\n";
            }
        }
        ProcessResult result;
        if (build_hit) {
            write_file(partial, cached_bytes);
            std::filesystem::permissions(partial,
                std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec |
                std::filesystem::perms::others_exec, std::filesystem::perm_options::add);
        } else {
            result = process(args, timeout_ms, output_limit);
            forward_process_output(result, true);
        }
        if (result.status != 0 || !std::filesystem::is_regular_file(partial)) {
            std::error_code ignored;
            std::filesystem::remove(partial, ignored);
            if (result.timed_out) std::cerr << "l001c: native toolchain timed out\n";
            if (result.was_cancelled) std::cerr << "l001c: native toolchain cancelled\n";
            std::cerr << "l001c: native toolchain failed; generated C: " << c_path;
            if (module_bundle) std::cerr << ", " << output.string() << ".units";
            std::cerr << "\n";
            add_record("toolchain", "native C compile or link failed", "L001-TOOL-002",
                       {}, {}, {}, {"generated C: " + c_path.string()});
            return result.was_cancelled ? 130 : 3;
        }
        std::filesystem::rename(partial, output);
        std::ostringstream metadata;
        metadata << "{\n  \"schema_version\": 1,\n  \"compiler_version\": \"0.1.0-m1\",\n"
                 << "  \"backend_version\": " << json_string(compiler_version) << ",\n"
                 << "  \"backend\": \"c17\",\n  \"target\": "
                 << json_string(manifest ? manifest->target : "host") << ",\n"
                 << "  \"profile\": " << json_string(release ? "release" : "debug") << ",\n"
                 << "  \"manifest_hash\": "
                 << json_string(manifest ? manifest->manifest_hash : "") << ",\n"
                 << "  \"entry_hash\": "
                 << json_string(manifest ? manifest->entry_hash :
                                l001::module_hash_hex(l001::module_hash(source))) << ",\n"
                 << "  \"source_hashes\": {";
        bool first_source = true;
        if (module_bundle) {
            for (const auto& [name, unit] : module_bundle->units) {
                (void)name;
                if (!first_source) metadata << ',';
                metadata << "\n    " << json_string(unit.path.string()) << ": "
                         << json_string(l001::module_hash_hex(l001::module_hash(unit.source)));
                first_source = false;
            }
        } else {
            metadata << "\n    " << json_string(input.string()) << ": "
                     << json_string(l001::module_hash_hex(l001::module_hash(source)));
        }
        auto recorded_args = args;
        recorded_args.back() = output.string();
        metadata << "\n  },\n  \"flags\": " << json_array(recorded_args)
                 << ",\n  \"artifact\": " << json_string(output.string())
                 << ",\n  \"lock_file\": "
                 << json_string(manifest ? (output.parent_path() / "l001.lock").string() : "")
                 << ",\n  \"generated_c\": [";
        for (size_t i = 0; i < c_paths.size(); ++i) {
            if (i) metadata << ',';
            metadata << json_string(c_paths[i].string());
        }
        metadata << "],\n  \"runtime_header\": "
                 << json_string(module_bundle ? output.string() + ".units/l001_runtime.h" : "")
                 << ",\n  \"module_header\": "
                 << json_string(module_bundle ? output.string() + ".units/l001_modules.h" : "")
                 << ",\n  \"ffi_trust_boundaries\": [";
        bool first_ffi = true;
        for (const auto& function : mir.functions) {
            if (!function.external) continue;
            if (!first_ffi) metadata << ',';
            metadata << json_string(function.name);
            first_ffi = false;
        }
        metadata << "],\n  \"ffi_assumptions\": "
                 << json_string("native definitions match declared C signatures and generated target layout; "
                                "native memory safety, lifetime, effects, and behavior are trusted")
                 << ",\n  \"native_input_hashes\": {";
        bool first_native = true;
        if (manifest) {
            std::map<std::string, std::string> native_hashes;
            auto add_hash = [&](const std::string& path, const std::string& hash) {
                auto [found, inserted] = native_hashes.emplace(path, hash);
                if (!inserted && found->second != hash)
                    throw l001::ManifestError("L001-CONFIG-005: native input changed during resolution: '" + path + "'");
            };
            for (const auto* package : l001::manifest_packages(*manifest)) {
                auto display = [&](const std::string& path) {
                    auto resolved = (package->root / path).lexically_normal();
                    auto relative = resolved.lexically_relative(manifest->root);
                    return !relative.empty() && *relative.begin() != std::filesystem::path("..")
                        ? relative.generic_string() : resolved.generic_string();
                };
                for (const auto& item : package->native_sources) add_hash(display(item.path), item.hash);
                for (const auto& item : package->native_include_dirs) add_hash(display(item.path), item.hash);
                for (const auto& item : package->native_libraries)
                    if (item.local_file) add_hash(display(item.value), item.content_hash);
            }
            for (const auto& [path, hash] : native_hashes) {
                if (!first_native) metadata << ',';
                metadata << "\n    " << json_string(path) << ": " << json_string(hash);
                first_native = false;
            }
        }
        metadata << "\n  },\n  \"dependency_hashes\": {";
        bool first_dependency = true;
        if (manifest) for (const auto& dependency : manifest->dependencies) {
            if (!first_dependency) metadata << ',';
            metadata << "\n    " << json_string(dependency.name) << ": "
                     << json_string(dependency.content_hash);
            first_dependency = false;
        }
        metadata << "\n  }\n}\n";
        write_atomic(output.string() + ".build.json", metadata.str());
        if (manifest) write_atomic(output.parent_path() / "l001.lock",
                                   manifest->lock_data(cc + " " + compiler_version));
        if (build_cache_state) {
            if (!build_hit) {
                auto bytes = read_file(output);
                write_atomic(cached_binary, bytes);
                write_atomic(cached_binary.string() + ".hash",
                             l001::cache_hash("l001-cached-binary-v1", bytes) + "\n");
            }
            write_atomic(cache_root / "build-state-v1.txt",
                         l001::serialize_invalidation_state(*build_cache_state));
            if (dump_invalidation) {
                auto report = invalidation_report_json(*build_cache_state, build_changes,
                                                       build_hit, true);
                if (json_diagnostics) emitted_invalidation_json = std::move(report);
                else std::cout << report << '\n';
            }
        }
        if (command == "run") {
            std::vector<std::string> child_args{std::filesystem::absolute(output).string()};
            child_args.insert(child_args.end(), run_args.begin(), run_args.end());
            auto child = process(child_args, timeout_ms, output_limit);
            if (json_diagnostics) {
                has_program_streams = true;
                program_stdout_base64 = base64_encode(child.stdout_text);
                program_stderr_base64 = base64_encode(child.stderr_text);
                program_stdout_truncated = child.stdout_truncated;
                program_stderr_truncated = child.stderr_truncated;
            } else forward_process_output(child);
            std::ostringstream execution;
            execution << "{\n  \"schema_version\": 1,\n  \"artifact\": "
                      << json_string(output.string()) << ",\n  \"status\": " << child.status
                      << ",\n  \"timed_out\": " << (child.timed_out ? "true" : "false")
                      << ",\n  \"cancelled\": " << (child.was_cancelled ? "true" : "false")
                      << ",\n  \"stdout_truncated\": "
                      << (child.stdout_truncated ? "true" : "false")
                      << ",\n  \"stderr_truncated\": "
                      << (child.stderr_truncated ? "true" : "false") << "\n}\n";
            write_atomic(output.string() + ".run.json", execution.str());
            if (child.timed_out) std::cerr << "l001c: program timed out\n";
            if (child.was_cancelled) std::cerr << "l001c: program cancelled\n";
            if (child.status != 0)
                add_record("runtime", "program exited with status " + std::to_string(child.status),
                           "L001-RUN-001", {}, {}, {}, {"artifact: " + output.string()});
            return child.status;
        }
        return 0;
    } catch (const Diagnostic& diagnostic) {
        add_source_record(diagnostic.what(), "L001-SRC-001", input, source, diagnostic.span,
                          module_bundle ? &*module_bundle : nullptr);
        if (module_bundle) {
            if (!json_diagnostics)
                std::cerr << module_bundle->diagnostic(diagnostic.span, diagnostic.what()) << "\n";
            return 1;
        }
        size_t line = static_cast<size_t>(source_line(source, diagnostic.span));
        size_t line_start = diagnostic.span.start == 0 ? 0 : source.rfind('\n', diagnostic.span.start - 1);
        if (line_start == std::string::npos) line_start = 0; else ++line_start;
        if (!json_diagnostics)
            std::cerr << input << ":" << line << ":" << (diagnostic.span.start - line_start + 1)
                      << ": error: " << diagnostic.what() << "\n";
        return 1;
    } catch (const l001::ModuleError& error) {
        std::string contents;
        if (error.has_span) {
            try { contents = read_file(error.path); } catch (...) { contents.clear(); }
        }
        add_record("source", error.message, error.code, error.path.string(),
                   error.has_span ? std::optional<Span>(error.span) : std::nullopt, contents);
        if (!json_diagnostics) std::cerr << error.what() << "\n";
        return 1;
    }
}

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
    std::signal(SIGINT, cancel_handler);
    std::signal(SIGTERM, cancel_handler);
    std::vector<std::string> filtered;
    filtered.emplace_back(argc > 0 ? argv[0] : "l001c");
    bool child_arguments = false;
    for (int i = 1; i < argc; ++i) {
        std::string option = argv[i];
        if (!child_arguments && option == "--diagnostics") {
            if (i + 1 >= argc || (std::string_view(argv[i + 1]) != "text" &&
                                  std::string_view(argv[i + 1]) != "json")) {
                std::cerr << "l001c: --diagnostics requires text or json\n";
                add_record("configuration", "--diagnostics requires text or json", "L001-CLI-001");
                if (json_diagnostics) print_json_diagnostics(2);
                return 2;
            }
            json_diagnostics = std::string_view(argv[++i]) == "json";
            continue;
        }
        filtered.push_back(std::move(option));
        if (filtered.back() == "--") child_arguments = true;
    }
    std::vector<char*> arguments;
    for (auto& item : filtered) arguments.push_back(item.data());
    int status = 0;
    try { status = run(static_cast<int>(arguments.size()), arguments.data()); }
    catch (const l001::ManifestError& error) {
        if (!json_diagnostics) std::cerr << "l001c: " << error.what() << "\n";
        add_record("configuration", error.what(), "L001-CONFIG-001");
        status = 2;
    }
    catch (const std::filesystem::filesystem_error& error) {
        if (!json_diagnostics) std::cerr << "l001c: " << error.what() << "\n";
        add_record("configuration", error.what(), "L001-CONFIG-001");
        status = 2;
    }
    catch (const std::exception& error) {
        if (!json_diagnostics) std::cerr << "l001c: internal error: " << error.what() << "\n";
        add_record("internal", error.what(), "L001-INTERNAL-001");
        status = 4;
    }
    if (json_diagnostics && !edit_response_emitted) print_json_diagnostics(status);
    return status;
}
