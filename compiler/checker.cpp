// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "checker.hpp"
#include "builtins.hpp"
#include "lexer.hpp"
#include "scalar.hpp"
#include "source.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace l001 {
namespace {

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
    bool handle = false;
    bool array = false;
    bool map = false;
    std::shared_ptr<Type> key;
    std::shared_ptr<Type> element;
    bool borrowed = false;
    bool mutable_borrow = false;
    Type() = default;
    Type(Scalar value) : scalar(value) {}
    explicit Type(std::string name, bool is_enum = false, bool is_text = false, bool is_handle = false)
        : record(std::move(name)), enumeration(is_enum), text(is_text), handle(is_handle) {}
    bool is_record() const { return !record.empty() && !enumeration && !text && !handle && !array && !map; }
    bool is_enum() const { return !record.empty() && enumeration && !text && !handle; }
    bool is_text() const { return text; }
    bool is_handle() const { return handle; }
    bool is_file() const { return handle && record == "File"; }
    bool is_array() const { return array; }
    bool is_map() const { return map; }
    bool is_nominal() const { return !record.empty(); }
    operator Scalar() const { return scalar; }
    bool operator==(const Type& other) const {
        return scalar == other.scalar && record == other.record && enumeration == other.enumeration &&
               text == other.text && handle == other.handle && array == other.array && map == other.map &&
               borrowed == other.borrowed && mutable_borrow == other.mutable_borrow &&
               ((!key && !other.key) || (key && other.key && *key == *other.key)) &&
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
Type map_of(Type key, Type value) {
    Type type("Map<" + type_name(key) + "," + type_name(value) + ">");
    type.map = true;
    type.key = std::make_shared<Type>(std::move(key));
    type.element = std::make_shared<Type>(std::move(value));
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

struct Param { std::string name; Type type; Span span; };
struct Expr;
struct MatchArmExpr {
    std::string name;
    Span name_span;
    std::unique_ptr<Expr> pattern_value;
    std::vector<Param> pattern_bindings;
    std::unique_ptr<Expr> body;
};
struct Expr {
    enum class Kind { Number, Float, Text, Bool, Unit, Name, Unary, Binary, Call, If, Match, Record, Field, Variant,
                      Array, Index, Try } kind;
    Span span;
    std::string value;
    std::vector<std::unique_ptr<Expr>> args;
    std::vector<std::string> field_names;
    std::vector<Span> field_spans;
    std::vector<MatchArmExpr> match_arms;
    bool consuming_match = false;
    Type type = Type::I64;
    uint64_t magnitude = 0;
    bool min_literal = false;
    bool called = false;
};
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
    bool exported_c = false;
    bool is_test = false;
    std::string test_name;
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
            else if (at("export")) program.functions.push_back(export_function());
            else if (at("test")) program.functions.push_back(test_decl());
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
        if (at("Array") || at("Map") || at("Option") || at("Result")) {
            Token start = tokens[cursor++];
            expect("<");
            std::vector<Type> args;
            if (!at(">") && !at(">>")) {
                do { args.push_back(type()); } while (take(","));
            }
            if (pending_type_gt) --pending_type_gt;
            else if (take(">>")) ++pending_type_gt;
            else expect(">");
            size_t required = (start.text == "Result" || start.text == "Map") ? 2 : 1;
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
            if (start.text == "Map") {
                Type result = map_of(args[0], args[1]);
                if (!semantic.map_layout(result.record))
                    throw Diagnostic(start.span, "internal map type layout is unavailable");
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
        if (const auto* handle = l001::find_builtin_handle(current().text)) {
            ++cursor;
            return Type(std::string(handle->name), false, false, true);
        }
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
        Function fn;
        fn.name = name.text;
        fn.span = {start.span.start, end.span.end};
        fn.params = std::move(params);
        fn.result = result;
        fn.statements = std::move(statements);
        return fn;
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
        Function fn;
        fn.name = name.text;
        fn.span = {start.span.start, end.span.end};
        fn.params = std::move(params);
        fn.result = result;
        fn.external = true;
        return fn;
    }
    Function export_function() {
        Token start = expect("export");
        Token abi = current();
        if (abi.kind != TokenKind::Text || abi.decoded != "C")
            throw Diagnostic(abi.span, "only export \"C\" is supported");
        ++cursor;
        Function fn = function();
        fn.span.start = start.span.start;
        fn.exported_c = true;
        return fn;
    }
    Function test_decl() {
        Token start = expect("test");
        Token name = current();
        if (name.kind != TokenKind::Text || name.decoded.empty())
            throw Diagnostic(name.span, "test declaration requires a nonempty quoted name");
        ++cursor;
        if (take("!")) {
            expect("{");
            while (!at("}") && !at("<end>")) {
                identifier();
                if (!take(",")) break;
            }
            expect("}");
        }
        auto [statements, end] = block();
        Function fn;
        fn.name = "$test$" + name.decoded;
        fn.test_name = name.decoded;
        fn.span = {start.span.start, end.span.end};
        fn.result = Type::Unit;
        fn.statements = std::move(statements);
        fn.is_test = true;
        return fn;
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
        if (at("match")) {
            Token begin = tokens[cursor++];
            bool consuming = take("move");
            auto node = std::make_unique<Expr>();
            node->kind = Expr::Kind::Match;
            node->consuming_match = consuming;
            node->args.push_back(expression());
            expect("{");
            while (!at("}") && !at("<end>")) {
                Token pattern = current();
                MatchArmExpr arm;
                arm.name_span = pattern.span;
                if (take("_")) {
                    arm.name = "_";
                } else if ((current().kind == TokenKind::Identifier &&
                            semantic.enum_layout(current().text)) ||
                           at("Some") || at("None") || at("Ok") || at("Err")) {
                    Token type_tok = tokens[cursor++];
                    if (type_tok.text == "Some" || type_tok.text == "None" ||
                        type_tok.text == "Ok" || type_tok.text == "Err") arm.name = type_tok.text;
                    else {
                        expect(".");
                        Token variant = identifier();
                        arm.name = type_tok.text + "." + variant.text;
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
                    arm.pattern_value = unary();
                    arm.name_span = arm.pattern_value->span;
                } else {
                    throw Diagnostic(pattern.span, "match pattern must be a variant, literal, or '_'");
                }
                expect("=>");
                arm.body = expression();
                node->match_arms.push_back(std::move(arm));
                if (!take(",")) break;
            }
            if (node->match_arms.empty()) throw Diagnostic(begin.span, "match requires at least one arm");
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
            if (fn.is_test) continue;
            if (!names.insert(fn.name).second)
                throw Diagnostic(fn.span, "duplicate function '" + fn.name + "'");
            auto symbol = semantic.function_symbol(fn.name);
            if (!symbol) throw Diagnostic(fn.span, "internal function resolution error");
            if (!functions.emplace(*symbol, &fn).second)
                throw Diagnostic(fn.span, "duplicate function '" + fn.name + "'");
        }
    }
    void check(bool library = false, bool c_lib = false, bool test_mode = false) {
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
            if (type.is_text() || type.is_handle()) return false;
            if (type.is_array()) {
                if (type.element->borrowed)
                    throw Diagnostic(at, "borrow type cannot be stored in Array<T>");
                visit(*type.element, at);
                return false;
            }
            if (type.is_map()) {
                if (!type.key->is_text() && *type.key != Type::Bool && !l001::integer_type(*type.key))
                    throw Diagnostic(at, "Map key type must be Text, Bool, or integer");
                if (type.element->borrowed)
                    throw Diagnostic(at, "borrow type cannot be stored in Map<K,V>");
                visit(*type.element, at);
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
        for (const auto& [name, layout] : semantic.arrays()) {
            (void)name;
            visit(array_of(checked_type(layout.element)), layout.origin.span);
        }
        for (const auto& [name, layout] : semantic.maps()) {
            (void)name;
            visit(map_of(checked_type(layout.key), checked_type(layout.value)), layout.origin.span);
        }
        for (const auto& [name, layout] : semantic.enums())
            if (layout.builtin) visit(Type(name, true), layout.origin.span);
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
        if (main == functions.end() && !library && !c_lib && !test_mode)
            throw Diagnostic({0, 0}, "missing fn main() -> I32");
        if (main != functions.end() && (main->second->external || main->second->exported_c ||
                                       !main->second->params.empty() ||
                                       main->second->result != Type::I32))
            throw Diagnostic(main->second->span, "main must have signature fn main() -> I32");
        if (c_lib) {
            bool has_export = false;
            for (const auto& fn : program.functions)
                if (fn.exported_c) { has_export = true; break; }
            if (!has_export)
                throw Diagnostic({0, 0}, "L001-CHECK-001: C library mode requires at least one export \"C\" function");
        }
        auto ffi_type = [&](Type type, Span at, bool result) {
            if (type.borrowed) {
                if (!result && type.is_array()) {
                    if (!type.element || type.element->is_nominal() || type.element->borrowed ||
                        type.element->scalar == Type::Unit)
                        throw Diagnostic(at, "L001-FFI-001: extern C array view requires non-Unit scalar element");
                    return;
                }
                throw Diagnostic(at, "L001-FFI-001: borrowed values cannot cross extern C; native retention cannot be checked");
            }
            if (type.is_text() || type.is_array() || type.is_map() || type.is_enum() || type.is_handle())
                throw Diagnostic(at, "L001-FFI-001: owned Text/Array/Map, native handles, and enum types cannot cross extern C");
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
            if (fn.external || fn.exported_c) {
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
                    fn.name.starts_with("l001_clone_") || fn.name.starts_with("l001_file_") ||
                    fn.name.starts_with("l001_slice_") || fn.name.starts_with("l001_tensor_") ||
                    fn.name.starts_with("l001_map_") ||
                    fn.name == "l001_panic" || fn.name == "l001_trap" ||
                    fn.name == "l001_valid_utf8" ||
                    fn.name == "panic" || fn.name == "main")
                    throw Diagnostic(fn.span, "L001-FFI-001: extern C symbol is reserved by C or the compiler");
                ffi_type(fn.result, fn.span, true);
                for (const auto& param : fn.params) {
                    ffi_type(param.type, param.span, false);
                    if (fn.exported_c && param.type.borrowed && param.type.mutable_borrow)
                        throw Diagnostic(param.span,
                            "L001-FFI-001: mutable borrowed arrays cannot cross export C; use &Array<T> for read-only views");
                }
                if (fn.external) continue;
            }
            current_result = fn.result;
            Environment locals;
            SymbolId owner{};
            if (fn.is_test) {
                for (const auto& decl : semantic.declarations()) {
                    const auto& hnode = semantic.node(decl.node);
                    if (hnode.kind == l001::HirKind::Test && hnode.name == fn.test_name) {
                        owner = decl.symbol;
                        break;
                    }
                }
                if (!owner.value) throw Diagnostic(fn.span, "internal test resolution error");
            } else {
                owner = *semantic.function_symbol(fn.name);
            }
            for (const auto& param : fn.params) {
                if (constant_declarations.contains(param.name))
                    throw Diagnostic(param.span, "shadowing or duplicate local '" + param.name + "'");
                auto symbol = semantic.parameter_symbol(owner, param.name);
                if (!symbol) throw Diagnostic(param.span, "internal parameter resolution error");
                if (!locals.emplace(param.name, LocalInfo{param.type, param.type.mutable_borrow, *symbol}).second)
                    throw Diagnostic(param.span, "duplicate parameter '" + param.name + "'");
            }
            if ((check_statements(fn.statements, locals, owner, fn.result, 0) & Falls) && !fn.is_test)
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
            if (builtin_variant_name(expr.value)) return;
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
            if (active) {
                auto root = root_of(expr);
                if (root && active->contains(*root) && active->at(*root))
                    throw Diagnostic(expr.span, "array index overlaps mutable borrow of root '" + *root + "'");
            }
            scan_move_expr(*expr.args[0], state, true, active);
            scan_move_expr(*expr.args[1], state, false, active);
            if (!copy_type(expr.type) && !place_read)
                throw Diagnostic(expr.span, "partial array moves are not supported");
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
        if (expr.kind == Expr::Kind::Match) {
            if (expr.consuming_match) consume_enum_subject(*expr.args[0], state, active);
            else scan_move_expr(*expr.args[0], state, false, active);
            std::optional<MoveState> joined;
            for (const auto& arm : expr.match_arms) {
                MoveState arm_state = state;
                for (const auto& binding : arm.pattern_bindings)
                    if (binding.name != "_" && !copy_type(binding.type))
                        arm_state.emplace(binding.name, true);
                ActiveBorrows arm_active = active ? *active : ActiveBorrows{};
                scan_move_expr(*arm.body, arm_state, false, &arm_active);
                MoveState projected = project(arm_state, state);
                joined = joined ? meet(std::move(*joined), projected) : std::move(projected);
            }
            if (joined) state = std::move(*joined);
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
        if (const auto* handle = l001::find_builtin_handle(id))
            return Type(std::string(handle->name), false, false, true);
        if (auto array = semantic.array_layout(id)) return array_of(checked_type(array->element));
        if (auto map = semantic.map_layout(id)) return map_of(checked_type(map->key), checked_type(map->value));
        if (auto record = semantic.record_layout(id)) return Type(record->name);
        if (auto enumeration = semantic.enum_layout(id)) return Type(enumeration->name, true);
        throw std::logic_error("unknown checked type ID");
    }
    bool copy_type(Type type) const {
        if (type.borrowed) return true;
        if (type.is_text() || type.is_handle()) return false;
        if (type.is_array() || type.is_map()) return false;
        if (type.is_record()) return semantic.record_layout(type.record)->copy;
        if (type.is_enum()) return semantic.enum_layout(type.record)->copy;
        return true;
    }
    bool cloneable_type(Type type) const {
        if (type.borrowed) return true;
        if (type.is_handle()) {
            const auto* spec = l001::find_builtin_handle(type.record);
            return spec && spec->cloneable;
        }
        if (type.is_text()) return true;
        if (type.is_array() || type.is_map()) return cloneable_type(*type.element);
        if (type.is_record()) {
            const auto* layout = semantic.record_layout(type.record);
            for (const auto& field : layout->fields)
                if (!cloneable_type(checked_type(field.type))) return false;
            return true;
        }
        if (type.is_enum()) {
            const auto* layout = semantic.enum_layout(type.record);
            for (const auto& variant : layout->variants)
                for (auto payload : variant.payload)
                    if (!cloneable_type(checked_type(payload))) return false;
            return true;
        }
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
    const l001::HirEnumLayout* option_layout(Type type) const {
        const auto* layout = type.is_enum() ? semantic.enum_layout(type.record) : nullptr;
        return layout && layout->builtin && layout->variants.size() == 2 &&
               layout->variants[0].name == "Some" && layout->variants[1].name == "None" ? layout : nullptr;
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
                        bool qualified = !layout->builtin || l001::is_qualified_builtin_enum(layout->name);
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
        if (expr.kind == Expr::Kind::If || expr.kind == Expr::Kind::Match || expr.kind == Expr::Kind::Text)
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
                if (const auto* layout = result_layout(*source))
                    return checked_type(layout->variants[0].payload[0]);
                if (const auto* layout = option_layout(*source))
                    return checked_type(layout->variants[0].payload[0]);
            }
        }
        if (expr.kind == Expr::Kind::Call) {
            if (expr.value == "std.discard_result") return Type::Unit;
            if (expr.value == "std.assert") return Type::Unit;
            if (expr.value == "std.array.len" || expr.value == "std.array.capacity") return Type::USize;
            if (expr.value == "std.array.push" || expr.value == "std.array.reserve" ||
                expr.value == "std.array.sort" || expr.value == "std.array.extend") return Type::Unit;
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
            if (expr.value == "std.map.len") return Type::USize;
            if (expr.value == "std.map.contains") return Type::Bool;
            if (expr.value == "std.map.clear") return Type::Unit;
            if ((expr.value == "std.map.get" || expr.value == "std.map.insert" ||
                 expr.value == "std.map.remove") && !expr.args.empty()) {
                const Expr& first = *expr.args[0];
                auto map = known_type(first.kind == Expr::Kind::Unary ? *first.args[0] : first, locals);
                if (map && map->is_map())
                    return Type("Option<" + type_name(*map->element) + ">", true);
            }
            if (expr.value == "std.map.keys" && !expr.args.empty()) {
                const Expr& first = *expr.args[0];
                auto map = known_type(first.kind == Expr::Kind::Unary ? *first.args[0] : first, locals);
                if (map && map->is_map()) return array_of(*map->key);
            }
            if (expr.value == "std.map.clone" && !expr.args.empty()) {
                const Expr& first = *expr.args[0];
                return known_type(first.kind == Expr::Kind::Unary ? *first.args[0] : first, locals);
            }
            if (expr.value == "std.text.clone" || expr.value == "std.text.concat" ||
                expr.value == "std.text.trim")
                return Type("Text", false, true);
            if (expr.value == "std.text.equals" || expr.value == "std.text.starts_with" ||
                expr.value == "std.text.ends_with" || expr.value == "std.text.contains")
                return Type::Bool;
            if (expr.value == "std.text.byte_len") return Type::USize;
            if (expr.value == "std.text.from_utf8" || expr.value == "std.text.slice_utf8")
                return Type("Result<Text,Utf8Error>", true);
            if (expr.value == "std.text.byte_at") return Type("Option<U8>", true);
            if (expr.value == "std.text.to_bytes") return array_of(Type(Type::U8));
            if (expr.value == "std.text.split") return array_of(Type("Text", false, true));
            if (expr.value == "std.text.find_byte") return Type("Option<USize>", true);
            if (expr.value.starts_with("std.console.")) return Type::Unit;
            if (expr.value == "std.process.arg_count") return Type::USize;
            if (expr.value == "std.process.arg" || expr.value == "std.env.get" ||
                expr.value == "std.path.file_name" || expr.value == "std.path.parent" ||
                expr.value == "std.path.extension" || expr.value == "std.io.mock_get_file")
                return Type("Option<Text>", true);
            if (expr.value == "std.io.mock_begin") return Type("IoMock", false, false, true);
            if (expr.value == "std.io.mock_set_file" || expr.value == "std.io.mock_set_env" ||
                expr.value == "std.io.mock_set_cwd" || expr.value == "std.io.mock_set_args")
                return Type::Unit;
            if (expr.value == "std.io.mock_stdout" || expr.value == "std.io.mock_stderr")
                return Type("Text", false, true);
            if (expr.value == "std.env.current_dir") return Type("Result<Text,IoError>", true);
            if (expr.value == "std.path.join") return Type("Text", false, true);
            if (expr.value == "std.path.is_absolute") return Type::Bool;
            if (expr.value == "std.fs.exists" || expr.value == "std.fs.is_file" ||
                expr.value == "std.fs.is_dir")
                return Type::Bool;
            if (expr.value == "std.fs.list_dir") return Type("Result<Array<Text>,IoError>", true);
            if (expr.value == "std.fs.read_bytes" || expr.value == "std.fs.read_chunk")
                return Type("Result<Array<U8>,IoError>", true);
            if (expr.value == "std.fs.read_text") return Type("Result<Text,IoError>", true);
            if (expr.value == "std.fs.open_read" || expr.value == "std.fs.open_write")
                return Type("Result<File,IoError>", true);
            if (expr.value == "std.fs.write_chunk")
                return Type("Result<USize,IoError>", true);
            if (expr.value == "std.fs.write_bytes" || expr.value == "std.fs.write_text" ||
                expr.value == "std.fs.flush" || expr.value == "std.fs.close" ||
                expr.value == "std.fs.mkdir_all")
                return Type("Result<Unit,IoError>", true);
            if (expr.value.starts_with("std.tensor.")) {
                std::string op = expr.value.substr(11);
                if (op == "from_f64" || op == "from_f32" || op == "add" || op == "sub" ||
                    op == "mul" || op == "matmul" || op == "add_bias" || op == "scale" ||
                    op == "tanh" || op == "relu" || op == "sum" || op == "mean" ||
                    op == "mse_loss" || op == "softmax_ce_loss" || op == "transpose" ||
                    op == "softmax" || op == "gelu" || op == "layer_norm" || op == "embedding" ||
                    op == "reshape" || op == "slice_cols" || op == "concat_cols" ||
                    op == "to_gpu" || op == "to_cpu")
                    return Type("Result<Tensor,TensorError>", true);
                if (op == "to_f64" || op == "grad_f64") return Type("Result<Array<F64>,TensorError>", true);
                if (op == "to_f32" || op == "grad_f32") return Type("Result<Array<F32>,TensorError>", true);
                if (op == "item_f64" || op == "grad_norm" || op == "clip_grad_norm")
                    return Type("Result<F64,TensorError>", true);
                if (op == "item_f32") return Type("Result<F32,TensorError>", true);
                if (op == "argmax_row") return Type("Result<USize,TensorError>", true);
                if (op == "backward" || op == "sgd_step" || op == "adamw_step")
                    return Type("Result<Unit,TensorError>", true);
                if (op == "zero_grad") return Type::Unit;
                if (op == "rows" || op == "cols") return Type::USize;
                if (op == "is_f64" || op == "is_gpu" || op == "gpu_available") return Type::Bool;
            }
            if (expr.value.starts_with("std.json.")) {
                std::string op = expr.value.substr(9);
                if (op == "parse" || op == "from_f64") return Type("Result<Json,JsonError>", true);
                if (op == "stringify") return Type("Text", false, true);
                if (op == "null" || op == "from_bool" || op == "from_i64" || op == "from_text" ||
                    op == "from_array" || op == "from_object" || op == "clone")
                    return Type("Json", false, false, true);
                if (op == "kind") return Type("JsonKind", true);
                if (op == "as_bool") return Type("Option<Bool>", true);
                if (op == "as_i64") return Type("Option<I64>", true);
                if (op == "as_f64") return Type("Option<F64>", true);
                if (op == "as_text") return Type("Option<Text>", true);
                if (op == "len") return Type::USize;
                if (op == "get_index" || op == "get_key") return Type("Option<Json>", true);
                if (op == "keys") return array_of(Type("Text", false, true));
                if (op == "to_array") return Type("Option<Array<Json>>", true);
                if (op == "to_object") return Type("Option<Map<Text,Json>>", true);
            }
            if (expr.value == "std.math.is_finite") return Type::Bool;
            if (expr.value.starts_with("std.math.")) {
                std::string op = expr.value.substr(9);
                if (op == "sqrt" || op == "exp" || op == "ln" || op == "cos" || op == "sin" ||
                    op == "abs" || op == "floor" || op == "ceil" || op == "pow" ||
                    op == "min" || op == "max")
                    return Type::F64;
            }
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
            if (element.borrowed)
                throw Diagnostic(expr.span, "borrow type cannot be stored in Array<T>");
            Type array = array_of(element);
            semantic.register_array(type_name(element), hir_type(element),
                {semantic.file_id(), expr.span, 0, semantic.document_hash(), std::nullopt, {}});
            if (copy_type(element))
                semantic.mark_enum_copy("Option<" + type_name(element) + ">");
            else
                semantic.mark_enum_owned("Option<" + type_name(element) + ">");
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
            if (const auto* layout = result_layout(subject)) {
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
            if (const auto* layout = option_layout(subject)) {
                if (!option_layout(current_result))
                    throw Diagnostic(expr.span, "postfix '?' requires an Option-returning function");
                Type inner = checked_type(layout->variants[0].payload[0]);
                require_expected(inner, expected, expr.span);
                annotate(expr, l001::HirKind::Try, inner);
                return inner;
            }
            throw Diagnostic(expr.args[0]->span, "postfix '?' requires Result<T,E> or Option<T>");
        }
        case Expr::Kind::Unary: {
            Expr& child = *expr.args[0];
            if (expr.value == "&" || expr.value == "&mut") {
                bool mut = expr.value == "&mut";
                if (!expected || !expected->borrowed)
                    throw Diagnostic(expr.span, "borrow is only allowed as a call argument");
                if (mut != expected->mutable_borrow)
                    throw Diagnostic(expr.span, "borrow mutability does not match parameter");
                if (mut && child.kind != Expr::Kind::Name && child.kind != Expr::Kind::Field &&
                    child.kind != Expr::Kind::Index)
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
                if (child.kind == Expr::Kind::Index)
                    throw Diagnostic(expr.span, "partial array moves are not supported");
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
            if (expr.value == "std.assert") {
                if (expr.args.size() != 2)
                    throw Diagnostic(expr.span, "std.assert requires condition (Bool) and message (&Text)");
                Type cond = expression(*expr.args[0], Type::Bool, locals, owner);
                if (cond != Type::Bool)
                    throw Diagnostic(expr.args[0]->span, "std.assert condition must be Bool");
                Type msg = expression(*expr.args[1], borrow_type(Type("Text", false, true), false), locals, owner);
                if (!msg.borrowed || msg.mutable_borrow || !msg.is_text())
                    throw Diagnostic(expr.args[1]->span, "std.assert message must be &Text");
                require_expected(Type::Unit, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "test_assert", hir_type(Type::Unit));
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
                             operation == "pop" || operation == "sort" || operation == "extend";
                if (!read && !write)
                    throw Diagnostic(expr.span, "unknown Array intrinsic '" + expr.value + "'");
                size_t arity = (operation == "push" || operation == "reserve" || operation == "extend") ? 2U : 1U;
                if (expr.args.size() != arity)
                    throw Diagnostic(expr.span, "Array intrinsic argument count mismatch");
                Expr& first = *expr.args[0];
                Type array = known_type(first.kind == Expr::Kind::Unary ? *first.args[0] : first,
                                        locals).value_or(Type::Unit);
                if (!array.is_array())
                    throw Diagnostic(first.span, "Array intrinsic requires Array<T> argument");
                if (array.element->borrowed)
                    throw Diagnostic(first.span, "borrow type cannot be stored in Array<T>");
                semantic.register_array(type_name(*array.element), hir_type(*array.element),
                    {semantic.file_id(), first.span, 0, semantic.document_hash(), std::nullopt, {}});
                if (copy_type(*array.element))
                    semantic.mark_enum_copy("Option<" + type_name(*array.element) + ">");
                else
                    semantic.mark_enum_owned("Option<" + type_name(*array.element) + ">");
                if (operation == "sort" && *array.element != Type::I64 &&
                    *array.element != Type::U64)
                    throw Diagnostic(first.span, "std.array.sort supports only Array<I64> and Array<U64>");
                if ((operation == "clone" || operation == "extend") && !cloneable_type(*array.element))
                    throw Diagnostic(first.span, "Array element type is not cloneable (contains native handle)");
                expression(first, borrow_type(array, write), locals, owner);
                if (operation == "push") expression(*expr.args[1], *array.element, locals, owner);
                if (operation == "reserve") expression(*expr.args[1], Type::USize, locals, owner);
                if (operation == "extend") expression(*expr.args[1], borrow_type(array, false), locals, owner);
                Type result = operation == "pop" ?
                              Type("Option<" + type_name(*array.element) + ">", true) :
                              operation == "clone" ? array :
                              read ? Type(Type::USize) : Type(Type::Unit);
                require_expected(result, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "array_" + operation, hir_type(result));
                expr.type = result;
                return result;
            }
            constexpr std::string_view map_prefix = "std.map.";
            if (expr.value.starts_with(map_prefix)) {
                std::string operation = expr.value.substr(map_prefix.size());
                if (operation == "new") {
                    if (!expr.args.empty())
                        throw Diagnostic(expr.span, "std.map.new takes no arguments");
                    if (!expected || !expected->is_map())
                        throw Diagnostic(expr.span, "L001-TYPE-AMBIGUOUS: std.map.new requires Map<K,V> context");
                    if (!expected->key->is_text() && *expected->key != Type::Bool &&
                        !l001::integer_type(*expected->key))
                        throw Diagnostic(expr.span, "Map key type must be Text, Bool, or integer");
                    semantic.register_map(type_name(*expected->key), hir_type(*expected->key),
                        type_name(*expected->element), hir_type(*expected->element),
                        {semantic.file_id(), expr.span, 0, semantic.document_hash(), std::nullopt, {}});
                    if (copy_type(*expected->element))
                        semantic.mark_enum_copy("Option<" + type_name(*expected->element) + ">");
                    else
                        semantic.mark_enum_owned("Option<" + type_name(*expected->element) + ">");
                    if (copy_type(*expected->key))
                        semantic.mark_enum_copy("Option<" + type_name(*expected->key) + ">");
                    else
                        semantic.mark_enum_owned("Option<" + type_name(*expected->key) + ">");
                    semantic.annotate_intrinsic(expr.span, "map_new", hir_type(*expected));
                    expr.type = *expected;
                    return *expected;
                }
                bool read = operation == "len" || operation == "contains" || operation == "get" ||
                            operation == "keys" || operation == "clone";
                bool write = operation == "insert" || operation == "remove" || operation == "clear";
                if (!read && !write)
                    throw Diagnostic(expr.span, "unknown Map intrinsic '" + expr.value + "'");
                size_t arity = operation == "insert" ? 3U :
                               (operation == "contains" || operation == "get" || operation == "remove") ? 2U : 1U;
                if (expr.args.size() != arity)
                    throw Diagnostic(expr.span, "Map intrinsic argument count mismatch");
                Expr& first = *expr.args[0];
                Type map = known_type(first.kind == Expr::Kind::Unary ? *first.args[0] : first,
                                      locals).value_or(Type::Unit);
                if (!map.is_map())
                    throw Diagnostic(first.span, "Map intrinsic requires Map<K,V> argument");
                semantic.register_map(type_name(*map.key), hir_type(*map.key),
                    type_name(*map.element), hir_type(*map.element),
                    {semantic.file_id(), first.span, 0, semantic.document_hash(), std::nullopt, {}});
                if (copy_type(*map.element))
                    semantic.mark_enum_copy("Option<" + type_name(*map.element) + ">");
                else
                    semantic.mark_enum_owned("Option<" + type_name(*map.element) + ">");
                if (copy_type(*map.key))
                    semantic.mark_enum_copy("Option<" + type_name(*map.key) + ">");
                else
                    semantic.mark_enum_owned("Option<" + type_name(*map.key) + ">");
                if (operation == "get" && !cloneable_type(*map.element))
                    throw Diagnostic(first.span, "Map value type is not cloneable (use std.map.remove to extract)");
                if (operation == "clone" && !cloneable_type(*map.element))
                    throw Diagnostic(first.span, "Map value type is not cloneable (contains native handle)");
                expression(first, borrow_type(map, write), locals, owner);
                Type lookup_key = map.key->is_text() ? borrow_type(*map.key, false) : *map.key;
                if (operation == "contains" || operation == "get" || operation == "remove")
                    expression(*expr.args[1], lookup_key, locals, owner);
                if (operation == "insert") {
                    expression(*expr.args[1], *map.key, locals, owner);
                    expression(*expr.args[2], *map.element, locals, owner);
                }
                Type result =
                    operation == "len" ? Type(Type::USize) :
                    operation == "contains" ? Type(Type::Bool) :
                    operation == "clear" ? Type(Type::Unit) :
                    operation == "keys" ? array_of(*map.key) :
                    operation == "clone" ? map :
                    Type("Option<" + type_name(*map.element) + ">", true);
                require_expected(result, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "map_" + operation, hir_type(result));
                expr.type = result;
                return result;
            }
            constexpr std::string_view text_prefix = "std.text.";
            if (expr.value.starts_with(text_prefix)) {
                std::string operation = expr.value.substr(text_prefix.size());
                size_t arity = operation == "clone" || operation == "byte_len" ||
                               operation == "from_utf8" || operation == "to_bytes" ||
                               operation == "trim" ? 1 :
                               operation == "equals" || operation == "concat" ||
                               operation == "starts_with" || operation == "ends_with" ||
                               operation == "contains" || operation == "split" ||
                               operation == "byte_at" ? 2 :
                               operation == "find_byte" || operation == "slice_utf8" ? 3 : 0;
                if (!arity) throw Diagnostic(expr.span, "unknown Text intrinsic '" + expr.value + "'");
                if (expr.args.size() != arity)
                    throw Diagnostic(expr.span, "Text intrinsic argument count mismatch");
                Type text_type("Text", false, true);
                Type bytes_type = array_of(Type(Type::U8));
                if (operation == "byte_at") {
                    expression(*expr.args[0], borrow_type(text_type, false), locals, owner);
                    expression(*expr.args[1], Type(Type::USize), locals, owner);
                    semantic.mark_enum_copy("Option<U8>");
                } else if (operation == "find_byte") {
                    expression(*expr.args[0], borrow_type(text_type, false), locals, owner);
                    expression(*expr.args[1], Type(Type::U8), locals, owner);
                    expression(*expr.args[2], Type(Type::USize), locals, owner);
                    semantic.mark_enum_copy("Option<USize>");
                } else if (operation == "slice_utf8") {
                    expression(*expr.args[0], borrow_type(text_type, false), locals, owner);
                    expression(*expr.args[1], Type(Type::USize), locals, owner);
                    expression(*expr.args[2], Type(Type::USize), locals, owner);
                } else if (operation == "to_bytes") {
                    expression(*expr.args[0], borrow_type(text_type, false), locals, owner);
                    semantic.register_array("U8", hir_type(Type(Type::U8)),
                        {semantic.file_id(), expr.span, 0, semantic.document_hash(), std::nullopt, {}});
                } else if (operation == "split") {
                    expression(*expr.args[0], borrow_type(text_type, false), locals, owner);
                    expression(*expr.args[1], borrow_type(text_type, false), locals, owner);
                    semantic.register_array("Text", hir_type(text_type),
                        {semantic.file_id(), expr.span, 0, semantic.document_hash(), std::nullopt, {}});
                } else {
                    for (auto& argument : expr.args)
                        expression(*argument, borrow_type(
                            operation == "from_utf8" ? bytes_type : text_type, false), locals, owner);
                }
                Type result = operation == "from_utf8" || operation == "slice_utf8" ?
                              Type("Result<Text,Utf8Error>", true) :
                              operation == "byte_at" ? Type("Option<U8>", true) :
                              operation == "find_byte" ? Type("Option<USize>", true) :
                              operation == "to_bytes" ? bytes_type :
                              operation == "split" ? array_of(text_type) :
                              operation == "byte_len" ? Type(Type::USize) :
                              (operation == "equals" || operation == "starts_with" ||
                               operation == "ends_with" || operation == "contains") ? Type(Type::Bool) :
                              text_type;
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
            constexpr std::string_view env_prefix = "std.env.";
            if (expr.value.starts_with(env_prefix)) {
                std::string operation = expr.value.substr(env_prefix.size());
                if (operation != "get" && operation != "current_dir")
                    throw Diagnostic(expr.span, "unknown env intrinsic '" + expr.value + "'");
                if (expr.args.size() != (operation == "get" ? 1U : 0U))
                    throw Diagnostic(expr.span, "env intrinsic argument count mismatch");
                if (operation == "get")
                    expression(*expr.args[0], borrow_type(Type("Text", false, true), false), locals, owner);
                Type result = operation == "get" ? Type("Option<Text>", true)
                                                 : Type("Result<Text,IoError>", true);
                require_expected(result, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "env_" + operation, hir_type(result));
                expr.type = result;
                return result;
            }
            constexpr std::string_view path_prefix = "std.path.";
            if (expr.value.starts_with(path_prefix)) {
                std::string operation = expr.value.substr(path_prefix.size());
                bool is_join = operation == "join";
                bool is_abs = operation == "is_absolute";
                bool is_opt = operation == "file_name" || operation == "parent" ||
                              operation == "extension";
                if (!is_join && !is_abs && !is_opt)
                    throw Diagnostic(expr.span, "unknown path intrinsic '" + expr.value + "'");
                size_t arity = is_join ? 2U : 1U;
                if (expr.args.size() != arity)
                    throw Diagnostic(expr.span, "path intrinsic argument count mismatch");
                Type ref_text = borrow_type(Type("Text", false, true), false);
                for (size_t i = 0; i < arity; ++i)
                    expression(*expr.args[i], ref_text, locals, owner);
                Type result = is_join ? Type("Text", false, true) :
                              is_abs ? Type(Type::Bool) : Type("Option<Text>", true);
                require_expected(result, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "path_" + operation, hir_type(result));
                expr.type = result;
                return result;
            }
            constexpr std::string_view io_prefix = "std.io.";
            if (expr.value.starts_with(io_prefix)) {
                std::string operation = expr.value.substr(io_prefix.size());
                Type io_mock_t("IoMock", false, false, true);
                Type ref_text = borrow_type(Type("Text", false, true), false);
                Type result = Type::Unit;
                if (operation == "mock_begin") {
                    if (!expr.args.empty())
                        throw Diagnostic(expr.span, "io intrinsic argument count mismatch");
                    result = io_mock_t;
                } else if (operation == "mock_set_file" || operation == "mock_set_env") {
                    if (expr.args.size() != 3U)
                        throw Diagnostic(expr.span, "io intrinsic argument count mismatch");
                    expression(*expr.args[0], borrow_type(io_mock_t, true), locals, owner);
                    expression(*expr.args[1], ref_text, locals, owner);
                    expression(*expr.args[2], ref_text, locals, owner);
                    result = Type::Unit;
                } else if (operation == "mock_set_cwd") {
                    if (expr.args.size() != 2U)
                        throw Diagnostic(expr.span, "io intrinsic argument count mismatch");
                    expression(*expr.args[0], borrow_type(io_mock_t, true), locals, owner);
                    expression(*expr.args[1], ref_text, locals, owner);
                    result = Type::Unit;
                } else if (operation == "mock_set_args") {
                    if (expr.args.size() != 2U)
                        throw Diagnostic(expr.span, "io intrinsic argument count mismatch");
                    Type text_t("Text", false, true);
                    semantic.register_array("Text", hir_type(text_t),
                        {semantic.file_id(), expr.span, 0, semantic.document_hash(), std::nullopt, {}});
                    expression(*expr.args[0], borrow_type(io_mock_t, true), locals, owner);
                    expression(*expr.args[1], borrow_type(array_of(text_t), false), locals, owner);
                    result = Type::Unit;
                } else if (operation == "mock_stdout" || operation == "mock_stderr") {
                    if (expr.args.size() != 1U)
                        throw Diagnostic(expr.span, "io intrinsic argument count mismatch");
                    expression(*expr.args[0], borrow_type(io_mock_t, false), locals, owner);
                    result = Type("Text", false, true);
                } else if (operation == "mock_get_file") {
                    if (expr.args.size() != 2U)
                        throw Diagnostic(expr.span, "io intrinsic argument count mismatch");
                    expression(*expr.args[0], borrow_type(io_mock_t, false), locals, owner);
                    expression(*expr.args[1], ref_text, locals, owner);
                    semantic.mark_enum_owned("Option<Text>");
                    result = Type("Option<Text>", true);
                } else {
                    throw Diagnostic(expr.span, "unknown io intrinsic '" + expr.value + "'");
                }
                require_expected(result, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "io_" + operation, hir_type(result));
                expr.type = result;
                return result;
            }
            constexpr std::string_view fs_prefix = "std.fs.";
            if (expr.value.starts_with(fs_prefix)) {
                std::string operation = expr.value.substr(fs_prefix.size());
                bool reading = operation == "read_bytes" || operation == "read_text";
                bool writing = operation == "write_bytes" || operation == "write_text";
                bool opening = operation == "open_read" || operation == "open_write";
                bool read_chunk = operation == "read_chunk";
                bool write_chunk = operation == "write_chunk";
                bool flush_or_close = operation == "flush" || operation == "close";
                bool stat_bool = operation == "exists" || operation == "is_file" ||
                                 operation == "is_dir";
                bool mkdir_all = operation == "mkdir_all";
                bool list_dir = operation == "list_dir";
                if (!reading && !writing && !opening && !read_chunk && !write_chunk &&
                    !flush_or_close && !stat_bool && !mkdir_all && !list_dir)
                    throw Diagnostic(expr.span, "unknown filesystem intrinsic '" + expr.value + "'");
                size_t arity = (reading || opening || flush_or_close || stat_bool ||
                                mkdir_all || list_dir) ? 1U : 2U;
                if (expr.args.size() != arity)
                    throw Diagnostic(expr.span, "filesystem intrinsic argument count mismatch");
                Type text_type("Text", false, true);
                Type file_type("File", false, false, true);
                if (reading || opening || stat_bool || mkdir_all || list_dir) {
                    expression(*expr.args[0], borrow_type(text_type, false), locals, owner);
                } else if (writing) {
                    expression(*expr.args[0], borrow_type(text_type, false), locals, owner);
                    Type payload = operation == "write_bytes" ? array_of(Type(Type::U8)) : text_type;
                    expression(*expr.args[1], borrow_type(payload, false), locals, owner);
                } else if (read_chunk) {
                    expression(*expr.args[0], borrow_type(file_type, true), locals, owner);
                    expression(*expr.args[1], Type(Type::USize), locals, owner);
                } else if (write_chunk) {
                    expression(*expr.args[0], borrow_type(file_type, true), locals, owner);
                    expression(*expr.args[1], borrow_type(array_of(Type(Type::U8)), false), locals, owner);
                } else if (operation == "flush") {
                    expression(*expr.args[0], borrow_type(file_type, true), locals, owner);
                } else {
                    expression(*expr.args[0], file_type, locals, owner);
                }
                if (list_dir)
                    semantic.register_array("Text", hir_type(text_type),
                        {semantic.file_id(), expr.span, 0, semantic.document_hash(), std::nullopt, {}});
                Type result = stat_bool ? Type(Type::Bool) : Type(
                    (operation == "read_bytes" || read_chunk) ? "Result<Array<U8>,IoError>" :
                    list_dir ? "Result<Array<Text>,IoError>" :
                    operation == "read_text" ? "Result<Text,IoError>" :
                    opening ? "Result<File,IoError>" :
                    write_chunk ? "Result<USize,IoError>" :
                    "Result<Unit,IoError>", true);
                require_expected(result, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "fs_" + operation, hir_type(result));
                expr.type = result;
                return result;
            }
            constexpr std::string_view tensor_prefix = "std.tensor.";
            if (expr.value.starts_with(tensor_prefix)) {
                std::string op = expr.value.substr(tensor_prefix.size());
                Type tensor_t("Tensor", false, false, true);
                bool ctor_f64 = op == "from_f64";
                bool ctor_f32 = op == "from_f32";
                bool binary = op == "add" || op == "sub" || op == "mul" || op == "matmul" ||
                              op == "add_bias" || op == "mse_loss" || op == "softmax_ce_loss" ||
                              op == "concat_cols";
                bool unary = op == "tanh" || op == "relu" || op == "sum" || op == "mean" ||
                             op == "transpose" || op == "softmax" || op == "gelu" ||
                             op == "to_gpu" || op == "to_cpu";
                bool scale_op = op == "scale";
                bool shape2_op = op == "reshape" || op == "slice_cols";
                bool layer_norm_op = op == "layer_norm";
                bool embedding_op = op == "embedding";
                bool backward_op = op == "backward";
                bool zero_grad_op = op == "zero_grad";
                bool sgd_op = op == "sgd_step";
                bool adamw_op = op == "adamw_step";
                bool meta_usize = op == "rows" || op == "cols";
                bool meta_bool = op == "is_f64" || op == "is_gpu";
                bool gpu_avail_op = op == "gpu_available";
                bool extract_f64 = op == "to_f64" || op == "grad_f64";
                bool extract_f32 = op == "to_f32" || op == "grad_f32";
                bool item_f64 = op == "item_f64" || op == "grad_norm";
                bool clip_grad_op = op == "clip_grad_norm";
                bool item_f32 = op == "item_f32";
                bool argmax_op = op == "argmax_row";
                if (!ctor_f64 && !ctor_f32 && !binary && !unary && !scale_op && !shape2_op &&
                    !layer_norm_op && !embedding_op && !backward_op && !zero_grad_op &&
                    !sgd_op && !adamw_op && !meta_usize && !meta_bool && !gpu_avail_op &&
                    !extract_f64 && !extract_f32 && !item_f64 && !clip_grad_op && !item_f32 && !argmax_op)
                    throw Diagnostic(expr.span, "unknown tensor intrinsic '" + expr.value + "'");
                size_t arity = adamw_op ? 9U :
                               (ctor_f64 || ctor_f32 || layer_norm_op) ? 4U :
                               shape2_op ? 3U :
                               (binary || scale_op || embedding_op || sgd_op || clip_grad_op || argmax_op) ? 2U :
                               gpu_avail_op ? 0U : 1U;
                if (expr.args.size() != arity)
                    throw Diagnostic(expr.span, "tensor intrinsic argument count mismatch");
                if (ctor_f64 || ctor_f32) {
                    expression(*expr.args[0], Type(Type::USize), locals, owner);
                    expression(*expr.args[1], Type(Type::USize), locals, owner);
                    expression(*expr.args[2], borrow_type(array_of(Type(ctor_f64 ? Type::F64 : Type::F32)), false),
                               locals, owner);
                    expression(*expr.args[3], Type(Type::Bool), locals, owner);
                } else if (binary) {
                    expression(*expr.args[0], borrow_type(tensor_t, false), locals, owner);
                    expression(*expr.args[1], borrow_type(tensor_t, false), locals, owner);
                } else if (scale_op) {
                    expression(*expr.args[0], borrow_type(tensor_t, false), locals, owner);
                    expression(*expr.args[1], Type(Type::F64), locals, owner);
                } else if (shape2_op) {
                    expression(*expr.args[0], borrow_type(tensor_t, false), locals, owner);
                    expression(*expr.args[1], Type(Type::USize), locals, owner);
                    expression(*expr.args[2], Type(Type::USize), locals, owner);
                } else if (layer_norm_op) {
                    expression(*expr.args[0], borrow_type(tensor_t, false), locals, owner);
                    expression(*expr.args[1], borrow_type(tensor_t, false), locals, owner);
                    expression(*expr.args[2], borrow_type(tensor_t, false), locals, owner);
                    expression(*expr.args[3], Type(Type::F64), locals, owner);
                } else if (embedding_op) {
                    expression(*expr.args[0], borrow_type(tensor_t, false), locals, owner);
                    expression(*expr.args[1], borrow_type(array_of(Type(Type::USize)), false), locals, owner);
                } else if (backward_op || zero_grad_op) {
                    expression(*expr.args[0], borrow_type(tensor_t, true), locals, owner);
                } else if (sgd_op || clip_grad_op) {
                    expression(*expr.args[0], borrow_type(tensor_t, true), locals, owner);
                    expression(*expr.args[1], Type(Type::F64), locals, owner);
                } else if (adamw_op) {
                    expression(*expr.args[0], borrow_type(tensor_t, true), locals, owner);
                    expression(*expr.args[1], borrow_type(tensor_t, true), locals, owner);
                    expression(*expr.args[2], borrow_type(tensor_t, true), locals, owner);
                    expression(*expr.args[3], Type(Type::F64), locals, owner);
                    expression(*expr.args[4], Type(Type::F64), locals, owner);
                    expression(*expr.args[5], Type(Type::F64), locals, owner);
                    expression(*expr.args[6], Type(Type::F64), locals, owner);
                    expression(*expr.args[7], Type(Type::F64), locals, owner);
                    expression(*expr.args[8], Type(Type::USize), locals, owner);
                } else if (argmax_op) {
                    expression(*expr.args[0], borrow_type(tensor_t, false), locals, owner);
                    expression(*expr.args[1], Type(Type::USize), locals, owner);
                } else if (!gpu_avail_op) {
                    expression(*expr.args[0], borrow_type(tensor_t, false), locals, owner);
                }
                Type result =
                    (ctor_f64 || ctor_f32 || binary || unary || scale_op || shape2_op || layer_norm_op || embedding_op) ?
                        Type("Result<Tensor,TensorError>", true) :
                    extract_f64 ? Type("Result<Array<F64>,TensorError>", true) :
                    extract_f32 ? Type("Result<Array<F32>,TensorError>", true) :
                    (item_f64 || clip_grad_op) ? Type("Result<F64,TensorError>", true) :
                    item_f32 ? Type("Result<F32,TensorError>", true) :
                    argmax_op ? Type("Result<USize,TensorError>", true) :
                    (backward_op || sgd_op || adamw_op) ? Type("Result<Unit,TensorError>", true) :
                    zero_grad_op ? Type(Type::Unit) :
                    meta_usize ? Type(Type::USize) : Type(Type::Bool);
                require_expected(result, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "tensor_" + op, hir_type(result));
                expr.type = result;
                return result;
            }
            constexpr std::string_view json_prefix = "std.json.";
            if (expr.value.starts_with(json_prefix)) {
                std::string op = expr.value.substr(json_prefix.size());
                Type json_t("Json", false, false, true);
                Type text_t("Text", false, true);
                size_t arity = 99;
                if (op == "null") arity = 0;
                else if (op == "parse" || op == "stringify" || op == "from_bool" || op == "from_i64" ||
                         op == "from_f64" || op == "from_text" || op == "from_array" || op == "from_object" ||
                         op == "clone" || op == "kind" || op == "as_bool" || op == "as_i64" ||
                         op == "as_f64" || op == "as_text" || op == "len" || op == "keys" ||
                         op == "to_array" || op == "to_object") arity = 1;
                else if (op == "get_index" || op == "get_key") arity = 2;
                else throw Diagnostic(expr.span, "unknown json intrinsic '" + expr.value + "'");
                if (expr.args.size() != arity)
                    throw Diagnostic(expr.span, "json intrinsic argument count mismatch");
                if (op == "parse" || op == "from_text") {
                    expression(*expr.args[0], borrow_type(text_t, false), locals, owner);
                } else if (op == "from_bool") {
                    expression(*expr.args[0], Type(Type::Bool), locals, owner);
                } else if (op == "from_i64") {
                    expression(*expr.args[0], Type(Type::I64), locals, owner);
                } else if (op == "from_f64") {
                    expression(*expr.args[0], Type(Type::F64), locals, owner);
                } else if (op == "from_array") {
                    expression(*expr.args[0], array_of(json_t), locals, owner);
                } else if (op == "from_object") {
                    semantic.mark_enum_owned("Option<Json>");
                    semantic.mark_enum_owned("Option<Text>");
                    expression(*expr.args[0], map_of(text_t, json_t), locals, owner);
                } else if (op == "get_index") {
                    expression(*expr.args[0], borrow_type(json_t, false), locals, owner);
                    expression(*expr.args[1], Type(Type::USize), locals, owner);
                } else if (op == "get_key") {
                    expression(*expr.args[0], borrow_type(json_t, false), locals, owner);
                    expression(*expr.args[1], borrow_type(text_t, false), locals, owner);
                } else if (op != "null") {
                    if (op == "to_object") {
                        semantic.mark_enum_owned("Option<Json>");
                        semantic.mark_enum_owned("Option<Text>");
                    }
                    expression(*expr.args[0], borrow_type(json_t, false), locals, owner);
                }
                Type result =
                    (op == "parse" || op == "from_f64") ? Type("Result<Json,JsonError>", true) :
                    op == "stringify" ? text_t :
                    (op == "null" || op == "from_bool" || op == "from_i64" || op == "from_text" ||
                     op == "from_array" || op == "from_object" || op == "clone") ? json_t :
                    op == "kind" ? Type("JsonKind", true) :
                    op == "as_bool" ? Type("Option<Bool>", true) :
                    op == "as_i64" ? Type("Option<I64>", true) :
                    op == "as_f64" ? Type("Option<F64>", true) :
                    op == "as_text" ? Type("Option<Text>", true) :
                    op == "len" ? Type(Type::USize) :
                    (op == "get_index" || op == "get_key") ? Type("Option<Json>", true) :
                    op == "keys" ? array_of(text_t) :
                    op == "to_array" ? Type("Option<Array<Json>>", true) :
                    Type("Option<Map<Text,Json>>", true);
                require_expected(result, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "json_" + op, hir_type(result));
                expr.type = result;
                return result;
            }
            constexpr std::string_view math_prefix = "std.math.";
            if (expr.value.starts_with(math_prefix)) {
                std::string op = expr.value.substr(math_prefix.size());
                bool unary = op == "sqrt" || op == "exp" || op == "ln" || op == "cos" ||
                             op == "sin" || op == "abs" || op == "floor" || op == "ceil";
                bool binary = op == "pow" || op == "min" || op == "max";
                bool pred = op == "is_finite";
                if (!unary && !binary && !pred)
                    throw Diagnostic(expr.span, "unknown math intrinsic '" + expr.value + "'");
                size_t arity = binary ? 2U : 1U;
                if (expr.args.size() != arity)
                    throw Diagnostic(expr.span, "math intrinsic argument count mismatch");
                for (size_t i = 0; i < arity; ++i)
                    expression(*expr.args[i], Type(Type::F64), locals, owner);
                Type result = pred ? Type(Type::Bool) : Type(Type::F64);
                require_expected(result, expected, expr.span);
                semantic.annotate_intrinsic(expr.span, "math_" + op, hir_type(result));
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
        case Expr::Kind::Match: {
            Type subject = expression(*expr.args[0], std::nullopt, locals, owner);
            std::optional<Type> arm_target = expected;
            if (subject.is_enum()) {
                const auto* layout = semantic.enum_layout(subject.record);
                if (!layout->copy && !expr.consuming_match)
                    throw Diagnostic(expr.args[0]->span,
                        "owned enum requires consuming 'match move' extraction");
                if (!layout->copy && expr.args[0]->kind == Expr::Kind::Name) {
                    auto found = locals.find(expr.args[0]->value);
                    if (found != locals.end() && found->second.type.borrowed)
                        throw Diagnostic(expr.args[0]->span,
                            "owned extraction from a borrowed value is not allowed");
                }
                std::set<std::string> patterns;
                bool wildcard = false;
                for (auto& arm : expr.match_arms) {
                    if (wildcard || patterns.size() == layout->variants.size())
                        throw Diagnostic(arm.name_span, "unreachable enum match arm");
                    if (arm.name == "_") {
                        wildcard = true;
                        semantic.annotate_pattern(arm.name_span, hir_type(subject), "_");
                        Type arm_type = expression(*arm.body, arm_target, locals, owner);
                        if (!arm_target) arm_target = arm_type;
                        continue;
                    }
                    const std::string prefix = layout->name + ".";
                    bool qualified = !layout->builtin || l001::is_qualified_builtin_enum(layout->name);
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
                    auto arm_locals = locals;
                    for (size_t i = 0; i < arm.pattern_bindings.size(); ++i) {
                        auto& binding = arm.pattern_bindings[i];
                        if (binding.name == "_") {
                            semantic.annotate_pattern(binding.span, variant->payload[i], "_");
                            continue;
                        }
                        if (arm_locals.contains(binding.name) || constant_declarations.contains(binding.name))
                            throw Diagnostic(binding.span, "shadowing or duplicate local '" + binding.name + "'");
                        binding.type = checked_type(variant->payload[i]);
                        SymbolId symbol = semantic.bind_pattern(binding.span, variant->payload[i], binding.name);
                        arm_locals.emplace(binding.name, LocalInfo{binding.type, false, symbol});
                    }
                    Type arm_type = expression(*arm.body, arm_target, arm_locals, owner);
                    if (!arm_target) arm_target = arm_type;
                }
                if (!wildcard && patterns.size() != layout->variants.size())
                    throw Diagnostic(expr.span, "nonexhaustive enum match for " + layout->name);
            } else {
                if (subject != Type::Bool && !l001::integer_type(subject))
                    throw Diagnostic(expr.args[0]->span, "scalar match requires Bool or integer subject");
                std::set<std::string> patterns;
                bool wildcard = false;
                for (auto& arm : expr.match_arms) {
                    if (wildcard) throw Diagnostic(arm.name_span, "unreachable match arm after wildcard");
                    if (subject == Type::Bool && patterns.contains("true") && patterns.contains("false"))
                        throw Diagnostic(arm.name_span, "unreachable match arm after exhaustive Bool patterns");
                    std::string key;
                    if (arm.name == "_") {
                        key = "_";
                        wildcard = true;
                    } else if (subject == Type::Bool) {
                        if (!arm.pattern_value || arm.pattern_value->kind != Expr::Kind::Bool)
                            throw Diagnostic(arm.name_span, "Bool match requires true, false, or '_'");
                        key = arm.pattern_value->value;
                    } else {
                        const Expr* number = arm.pattern_value.get();
                        bool negative = number && number->kind == Expr::Kind::Unary && number->value == "-" &&
                                        number->args.size() == 1;
                        if (negative) number = number->args[0].get();
                        if (!number || number->kind != Expr::Kind::Number)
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
                    Type arm_type = expression(*arm.body, arm_target, locals, owner);
                    if (!arm_target) arm_target = arm_type;
                }
                if (subject == Type::Bool) {
                    if (!wildcard && !(patterns.contains("true") && patterns.contains("false")))
                        throw Diagnostic(expr.span, "nonexhaustive Bool match");
                } else if (!wildcard) {
                    throw Diagnostic(expr.span, "integer match requires wildcard arm");
                }
            }
            if (!arm_target) throw Diagnostic(expr.span, "match expression requires at least one arm");
            if (arm_target->borrowed)
                throw Diagnostic(expr.span, "borrow cannot escape through a match expression");
            require_expected(*arm_target, expected, expr.span);
            annotate(expr, l001::HirKind::MatchExpression, *arm_target);
            return *arm_target;
        }
        }
        throw Diagnostic(expr.span, "internal type-checking error");
    }
};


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
                           syntax.detail != "Text" && !l001::is_builtin_handle(syntax.detail) &&
                           syntax.detail != "Array" && syntax.detail != "Map") ||
                          (!syntax.children.empty() && syntax.detail != "Option" &&
                           syntax.detail != "Result" && syntax.detail != "Array" &&
                           syntax.detail != "Map");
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


} // namespace

void check_program(const Cst& cst, SemanticModel& semantic, bool library, bool c_lib, bool test_mode) {
    preflight_checked_syntax(cst, semantic, library || c_lib || test_mode);
    Program program = M0Parser(cst.lexed.tokens, semantic).parse();
    Checker(program, semantic).check(library, c_lib, test_mode);
}

} // namespace l001
