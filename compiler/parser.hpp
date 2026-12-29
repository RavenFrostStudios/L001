// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include "lexer.hpp"

#include <string>
#include <vector>

namespace l001 {

enum class CstKind {
    File, Module, Import, Function, ExternFunction, Test, Record, Enum, Constant,
    Field, Variant, Parameter, Type, Effects, Block, Binding, Assignment,
    Return, IfStatement, While, For, Match, MatchArm, Break, Continue,
    ExpressionStatement, Pattern, IfExpression, MatchExpression, ArrayExpression,
    RecordExpression, Call, Index, FieldAccess, Try, Unary, Binary,
    Literal, Name, Group
};

struct CstNode {
    CstKind kind;
    Span span;
    size_t token_begin;
    size_t token_end;
    std::vector<size_t> children;
    std::string detail;
};

struct SyntaxError {
    std::string code;
    std::string message;
    Span span;
};

struct Cst {
    LexedSource lexed;
    std::vector<CstNode> nodes;
    std::vector<SyntaxError> errors;
    size_t root = 0;
};

Cst parse_cst(LexedSource source);
const char* cst_kind_name(CstKind kind);

} // namespace l001
