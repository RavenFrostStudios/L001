// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "../compiler/parser.hpp"
#include "../compiler/source.hpp"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace l001;

static int cases = 0;
static void require(bool okay, std::string_view what) {
    if (!okay) throw std::runtime_error(std::string(what));
}
static Cst parse(std::string source) {
    SourceSnapshot snapshot(std::move(source), "fixture.l001");
    return parse_cst(lex(snapshot));
}
static bool has(const Cst& cst, CstKind kind) {
    for (const auto& node : cst.nodes) if (node.kind == kind) return true;
    return false;
}
static void positive(std::string_view label, std::string source, std::vector<CstKind> kinds) {
    auto cst = parse(std::move(source));
    if (!cst.errors.empty())
        throw std::runtime_error(std::string(label) + ": " + cst.errors.front().code + " " + cst.errors.front().message);
    for (auto kind : kinds) require(has(cst, kind), cst_kind_name(kind));
    ++cases;
}
static void negative(std::string_view label, std::string source, std::string_view code,
                     std::string_view offending, size_t width) {
    size_t offset = source.find(offending);
    require(offset != std::string::npos, "bad test fixture");
    auto cst = parse(std::move(source));
    if (cst.errors.empty()) throw std::runtime_error(std::string(label) + ": expected error");
    require(cst.errors.front().code == code, label);
    require(cst.errors.front().span.start == offset, label);
    require(cst.errors.front().span.end == offset + width, label);
    require(cst.errors.size() <= 20, "unbounded errors");
    ++cases;
}

int main() {
    try {
        positive("M0", "module demo; fn main() -> I32 { return 1 + 2 * 3; }",
                 {CstKind::File, CstKind::Module, CstKind::Function, CstKind::Block,
                  CstKind::Return, CstKind::Binary, CstKind::Literal, CstKind::Type});
        positive("declarations", R"(/// documentation
module app.core;
import std.console;
pub record Pair { left: I32, right: Option<Result<I32, Text>>, }
pub enum Outcome { Empty, Found(I32, Text), }
pub const LIMIT: USize = 10;
extern "C" fn native(value: &I32) -> I32 !{ffi};
pub fn read(value: &mut Array<Option<I32>>) -> Result<I32, Text> !{io, ffi} {
  return Ok(1);
}
)", {CstKind::Import, CstKind::Record, CstKind::Field, CstKind::Enum,
     CstKind::Variant, CstKind::Constant, CstKind::ExternFunction,
     CstKind::Parameter, CstKind::Effects, CstKind::Type, CstKind::Call});
        positive("statements", R"(module app;
fn run(n: I32) -> I32 {
  let item: I32 = 1;
  var sum = 0;
  sum = sum + item;
  if n > 0 { sum = sum + 1; } else if n == 0 { sum = 2; } else { sum = 3; }
  while sum < 5 { sum = sum + 1; break; continue; }
  for i in 0 .. n { sum = sum + i; }
  match move Some(n) { Some(x) => { sum = x; }, None => { sum = 0; }, }
  return sum;
}
)", {CstKind::Binding, CstKind::Assignment, CstKind::IfStatement,
     CstKind::While, CstKind::For, CstKind::Match, CstKind::MatchArm,
     CstKind::Pattern, CstKind::Break, CstKind::Continue});
        positive("expressions", R"(module app;
fn calc(a: I32) -> I32 {
  let xs = [1, 2, 3];
  let p = Pair { left: a, right: 2 };
  let other = app.Pair { left: 1, right: 2 };
  let q = (xs[0] + p.left);
  xs[0] = q;
  p.left = q;
  let z = if true { q } else { 0 };
  let flag = !false || true && false;
  let bits = ~a << 1 & 7 ^ 2 | 1;
  let answer = load()?.field;
  let borrowed = &mut xs;
  move p;
  return z;
}
)", {CstKind::ArrayExpression, CstKind::RecordExpression,
     CstKind::Index, CstKind::FieldAccess, CstKind::IfExpression,
     CstKind::Try, CstKind::Unary, CstKind::ExpressionStatement,
     CstKind::Group});
        positive("qualified calls and patterns", R"(module app;
import std.array;
enum SearchOutcome { Found(USize), Missing, }
fn probe(outcome: SearchOutcome, values: &Array<I64>) -> Option<USize> {
  for i in 0 .. std.array.len(values) { std.array.sort(&mut values); }
  match outcome {
    SearchOutcome.Found(index) => { return Some(index); },
    SearchOutcome.Missing => { return None; },
    _ => { return None; },
  }
}
)", {CstKind::FieldAccess, CstKind::Call, CstKind::Pattern,
     CstKind::For, CstKind::Match});
        positive("literal patterns and empty forms", R"(module app;
record Empty {}
enum Status { Ready, }
fn f() -> Unit !{} {
  let empty = [];
  match 1 { 0 => { return; }, true => { return; }, }
}
)", {CstKind::Record, CstKind::Enum, CstKind::ArrayExpression,
     CstKind::Pattern, CstKind::Return, CstKind::Effects});
        positive("qualified type", "module x; fn f(x: Result<app.Error, std.Maybe<I32>>) -> app.Value { return x; }",
                 {CstKind::Type, CstKind::Parameter});
        positive("floating and text literals", "module x; fn f() -> F64 { let x = 1.2e3; let t = \"hi\\n\"; return x; }",
                 {CstKind::Literal, CstKind::Binding});
        positive("operator and intrinsic forms", R"(module x;
fn f(a: I32, b: I32) -> I32 {
  let arith = a / b % 2 - -a;
  let shifts = a << 1 >> 1;
  let relations = a <= b || a >= b || a != b || a == b;
  let bits = a & b ^ a | b;
  let borrow = &a;
  let empty = None;
  let failed = Err("no");
  panic("stop");
  return arith;
}
)", {CstKind::Binary, CstKind::Unary, CstKind::Call,
     CstKind::Name, CstKind::ExpressionStatement});
        {
            std::string source = "/// docs\nmodule x; // tail\nfn main() -> I32 { return 1; }";
            auto cst = parse(source);
            require(cst.errors.empty(), "lossless parse");
            require(cst.lexed.trivia.size() >= 4, "trivia retained");
            require(cst.lexed.trivia[0].kind == TriviaKind::DocComment, "doc kind");
            require(cst.lexed.tokens[0].trivia_end > cst.lexed.tokens[0].trivia_begin, "token trivia bounds");
            require(cst.nodes[cst.root].span.start == 0, "root span start");
            require(cst.nodes[cst.root].span.end == source.size(), "root span end");
            ++cases;
        }
        {
            auto cst = parse("module x; fn f(v: Result<Option<I32>, Result<I64, Text>>) -> I32 { return 8 >> 1; }");
            require(cst.errors.empty(), "generic closers");
            bool shift = false, close = false;
            for (const auto& token : cst.lexed.tokens) if (token.text == ">>") close = true;
            for (const auto& node : cst.nodes) if (node.kind == CstKind::Binary && node.detail == ">>") shift = true;
            require(close && shift, "generic closer and shift remain distinct contexts");
            ++cases;
        }
        {
            auto cst = parse("module x; fn f() -> I32 { return 1 + 2 * 3; }");
            require(cst.errors.empty(), "precedence parse");
            bool correct = false;
            for (const auto& node : cst.nodes)
                if (node.kind == CstKind::Binary && node.detail == "+" && node.children.size() == 2 &&
                    cst.nodes[node.children[1]].detail == "*") correct = true;
            require(correct, "multiplication precedence");
            ++cases;
        }
        negative("comparison chain", "module x; fn f() -> Bool { return 1 < 2 < 3; }",
                 "L001-SYN-006", "< 3", 1);
        negative("future syntax", "module x; requires true;", "L001-SYN-005", "requires", 8);
        negative("missing expression", "module x; fn f() -> I32 { let x = ; return 0; }",
                 "L001-SYN-002", "; return", 1);
        negative("missing type", "module x; fn f() -> { return 1; }",
                 "L001-SYN-003", "{ return", 1);
        negative("missing pattern", "module x; fn f() -> I32 { match 1 { => { return 1; } } return 0; }",
                 "L001-SYN-004", "=>", 2);
        negative("match guard", "module x; fn f() -> I32 { match 1 { Some(x) if true => { return 1; } } return 0; }",
                 "L001-SYN-005", "if true", 2);
        negative("assignment expression", "module x; fn f() -> I32 { return (x = 1); }",
                 "L001-SYN-001", "= 1", 1);
        negative("range expression", "module x; fn f() -> I32 { return 1 .. 2; }",
                 "L001-SYN-001", ".. 2", 2);
        negative("keyword type", "module x; fn f() -> return { return 1; }",
                 "L001-SYN-003", "return {", 6);
        negative("unsupported ABI", "module x; extern \"Rust\" fn f() -> I32;",
                 "L001-SYN-005", "\"Rust\"", 6);
        {
            bool caught = false;
            try { parse("module x; /* comment */ fn f() -> I32 { return 1; }"); }
            catch (const Diagnostic& error) {
                caught = std::string(error.what()).find("L001-SYN-005") != std::string::npos &&
                         error.span.start == 10 && error.span.end == 12;
            }
            require(caught, "block comment unsupported span");
            ++cases;
        }
        {
            auto cst = parse("module x; fn bad() -> I32 { let x = ; } fn good() -> I32 { return 1; }");
            require(!cst.errors.empty(), "recovery emits error");
            bool good = false;
            for (const auto& n : cst.nodes)
                if (n.kind == CstKind::Function && n.detail == "good") good = true;
            require(good, "recovery preserves following function");
            ++cases;
        }
        {
            auto cst = parse("module x; fn bad() -> I32 { return 0; fn good() -> I32 { return 1; }");
            require(!cst.errors.empty() && cst.errors.front().code == "L001-SYN-001", "missing brace error");
            bool good = false;
            for (const auto& n : cst.nodes)
                if (n.kind == CstKind::Function && n.detail == "good") good = true;
            require(good, "recovery after missing brace");
            ++cases;
        }
        {
            std::string source = "module x;";
            for (int i = 0; i < 200; ++i) source += " fn f() -> I32 { let x = ; }";
            auto cst = parse(source);
            require(cst.errors.size() == 20, "error cap");
            ++cases;
        }
        {
            std::string source = "module x; fn f() -> I32 { return ";
            source.append(300, '(');
            source += "1";
            source.append(300, ')');
            source += "; }";
            auto cst = parse(source);
            require(!cst.errors.empty() && cst.errors.front().code == "L001-SYN-007", "nesting limit");
            require(cst.errors.size() <= 20, "bounded nesting errors");
            ++cases;
        }
        std::cout << "L001_CASES=" << cases << "\n";
    } catch (const std::exception& error) {
        std::cerr << "parser case " << cases + 1 << " failed: " << error.what() << "\n";
        return EXIT_FAILURE;
    }
}
