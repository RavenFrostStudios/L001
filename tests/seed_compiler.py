#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Bounded independent oracle, differential, rejection and driver checks."""
import argparse
import hashlib
import json
from pathlib import Path
import platform
import random
import re
import subprocess
import sys
import time


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


class Suite:
    def __init__(self, args):
        self.args = args
        self.root = args.root.resolve()
        self.workspace = args.workspace.resolve()
        self.commands = []
        self.cases = 0
        self.started = time.monotonic()
        self.seed = 1001

    def run(self, argv, expected=0, timeout=30):
        argv = list(map(str, argv))
        started = time.monotonic()
        try:
            value = subprocess.run(argv, cwd=self.workspace, capture_output=True, timeout=timeout)
        except subprocess.TimeoutExpired as error:
            self.commands.append({"argv": argv, "timeout": True, "seconds": time.monotonic() - started})
            raise AssertionError(f"timed out: {argv}") from error
        self.commands.append({"argv": argv, "exit": value.returncode,
                              "stdout": value.stdout.decode("utf-8", errors="replace"),
                              "stderr": value.stderr.decode("utf-8", errors="replace"),
                              "seconds": time.monotonic() - started})
        assert value.returncode == expected, (argv, expected, value.returncode, value.stdout, value.stderr)
        return value

    def write_source(self, name, text):
        path = self.workspace / (name + ".l001")
        path.write_bytes(text.encode() if isinstance(text, str) else text)
        return path

    def native(self, source, output, mode):
        flags = ["-std=c17", "-O0" if mode == "debug" else "-O2", "-fno-fast-math", "-ffp-contract=off"]
        if mode == "ubsan":
            flags += ["-fsanitize=undefined", "-fno-sanitize-recover=all"]
        if "clang" in Path(self.args.cc).name:
            flags.append("-fuse-ld=lld")
        self.run([self.args.cc, *flags, source, "-o", output], timeout=60)

    def emit(self, seedc, source, output):
        original = source.read_bytes()
        report = self.run([seedc, source, output])
        assert not report.stdout and not report.stderr and source.read_bytes() == original
        assert output.is_file() and b"RavenFrostStudios" in output.read_bytes()
        return output

    def differential(self, seedc, name, source_text, status):
        source = self.write_source(name, source_text)
        generated = self.emit(seedc, source, self.workspace / (name + ".c"))
        for mode in ("debug", "release"):
            candidate = self.workspace / (name + "-seed-" + mode)
            reference = self.workspace / (name + "-reference-" + mode)
            self.native(generated, candidate, mode)
            flags = ["--release"] if mode == "release" else []
            self.run([self.args.compiler, "build", source, "-o", reference, "--cc", self.args.cc, *flags], timeout=60)
            observed = self.run([candidate], expected=status, timeout=5)
            baseline = self.run([reference], expected=status, timeout=5)
            assert observed.stdout == baseline.stdout == b""
            assert observed.stderr == baseline.stderr
            if status == 101:
                assert re.fullmatch(rb"L001 runtime trap at source line [1-9][0-9]*\n", observed.stderr)
            self.cases += 1
        sanitized = self.workspace / (name + "-seed-ubsan")
        self.native(generated, sanitized, "ubsan")
        observed = self.run([sanitized], expected=status, timeout=5)
        assert observed.stdout == baseline.stdout and observed.stderr == baseline.stderr
        self.cases += 1

    def negative(self, seedc, name, text, code, focus=None, reference_rejects=True):
        source = self.write_source(name, text)
        output = self.workspace / (name + ".c")
        output.write_bytes(b"preserve existing artifact\n")
        before = source.read_bytes()
        diagnostic = self.run([seedc, source, output], expected=1)
        assert source.read_bytes() == before and output.read_bytes() == b"preserve existing artifact\n"
        assert not diagnostic.stdout
        match = re.fullmatch(rb"SC-([2-8]) bytes \[([0-9]+), ([0-9]+)\): [^\n]+\n", diagnostic.stderr)
        assert match and int(match[1]) == code, diagnostic.stderr
        start, end = int(match[2]), int(match[3])
        assert 0 <= start <= end <= len(before)
        if focus is not None:
            assert before[start:end] == focus.encode(), (name, start, end, before[start:end], focus)
        if reference_rejects:
            self.run([self.args.compiler, "check", source], expected=1)
        self.cases += 1

    def oracle(self, seedc, name):
        rng = random.Random(self.seed)
        cases = []
        for bits in (32, 64):
            lo, hi = -(1 << (bits - 1)), (1 << (bits - 1)) - 1
            edges = [(lo, 0, "+"), (hi, 0, "+"), (lo, lo, "-"), (hi, hi, "-"),
                     (lo, 1, "*"), (hi, 1, "*"), (lo, 1, "/"), (lo, 3, "%"),
                     (-7, 3, "/"), (-7, 3, "%"), (7, -3, "/"), (7, -3, "%"),
                     (-7, -3, "/"), (-7, -3, "%"), (0, hi, "*"), (-1, hi, "*"),
                     (-1, lo + 1, "*"), (lo, -1, "+"), (hi, -1, "-")]
            edges = edges[:17]  # The final two are traps, tested separately below.
            for _ in range(30):
                edges.append((rng.randint(-10000, 10000), rng.choice([-19, -3, 1, 3, 19]), rng.choice(["+", "-", "*", "/", "%"])))
            for left, right, operator in edges:
                quotient = (abs(left) // abs(right)) * (-1 if (left < 0) != (right < 0) else 1) if right else 0
                expected = {"+": lambda: left + right, "-": lambda: left - right,
                            "*": lambda: left * right, "/": lambda: quotient,
                            "%": lambda: left - quotient * right}[operator]()
                assert lo <= expected <= hi
                cases.append((bits, left, right, operator, expected))
        source_text = "module oracle;\n" + "\n".join(
            f"fn probe_{index}() -> I{bits} {{ let a: I{bits} = {left}; let b: I{bits} = {right}; return a {operator} b; }}"
            for index, (bits, left, right, operator, _) in enumerate(cases)) + "\nfn main() -> I32 { return 0; }\n"
        source = self.write_source(name, source_text)
        generated = self.emit(seedc, source, self.workspace / (name + ".c"))
        reference = self.workspace / (name + "-reference")
        self.run([self.args.compiler, "build", source, "-o", reference, "--cc", self.args.cc], timeout=60)
        expected_output = "".join(str(case[4]) + "\n" for case in cases).encode()
        for compiler_kind, included, prefix in (("seed", generated, "f"), ("reference", Path(str(reference) + ".c"), "l001_fn_probe_")):
            wrapper = self.workspace / (name + "-" + compiler_kind + "-oracle.c")
            wrapper.write_text("#define main original_entry\n#include \"" + included.name + "\"\n#undef main\n"
                               "#include <inttypes.h>\nint main(void) {\n" + "".join(
                                   f'printf("%" PRId64 "\\n", (int64_t){prefix}{index}());\n'
                                   for index in range(len(cases))) + "return 0; }\n")
            for mode in (("debug", "release", "ubsan") if compiler_kind == "seed" else ("debug", "release")):
                executable = self.workspace / (name + "-" + compiler_kind + "-" + mode)
                self.native(wrapper, executable, mode)
                observed = self.run([executable], timeout=5)
                assert observed.stdout == expected_output and not observed.stderr
        # Count one differential input per profile, not every subprocess invocation.
        self.cases += len(cases) * 3
        return generated

    def trap_matrix(self, seedc):
        cases = []
        for bits in (32, 64):
            lo, hi = -(1 << (bits - 1)), (1 << (bits - 1)) - 1
            for name, expression in (("add", f"{hi} + 1"), ("sub", f"{lo} - 1"),
                                     ("mul", f"{hi} * 2"), ("neg", f"-({lo})"),
                                     ("div_min", f"{lo} / -1"), ("mod_min", f"{lo} % -1"),
                                     ("div_zero", "42 / 0"), ("mod_zero", "42 % 0")):
                cases.append({"bits": bits, "name": name, "expression": expression})
        text = "module traps;\n" + "\n".join(
            f"fn probe_{index}() -> I{case['bits']} {{ return {case['expression']}; }}"
            for index, case in enumerate(cases)) + "\nfn main() -> I32 { return 0; }\n"
        source = self.write_source("trap_matrix", text)
        generated = self.emit(seedc, source, self.workspace / "trap_matrix.c")
        reference = self.workspace / "trap_matrix-reference"
        self.run([self.args.compiler, "build", source, "-o", reference, "--cc", self.args.cc], timeout=60)
        observations = {}
        for compiler_kind, included, prefix in (("seed", generated, "f"), ("reference", Path(str(reference) + ".c"), "l001_fn_probe_")):
            wrapper = self.workspace / ("traps-" + compiler_kind + ".c")
            wrapper.write_text('#define main original_entry\n#include "' + included.name + '"\n#undef main\n'
                               'int main(int argc,char **argv) { if (argc!=2) return 2; switch (atoi(argv[1])) {\n' +
                               "".join(f"case {index}: (void){prefix}{index}(); return 0;\n" for index in range(len(cases))) +
                               "default: return 2; } }\n")
            modes = ("debug", "release", "ubsan") if compiler_kind == "seed" else ("debug", "release")
            for mode in modes:
                executable = self.workspace / ("traps-" + compiler_kind + "-" + mode)
                self.native(wrapper, executable, mode)
                for index, case in enumerate(cases):
                    observed = self.run([executable, str(index)], expected=101, timeout=5)
                    assert observed.stdout == b""
                    assert observed.stderr == f"L001 runtime trap at source line {index + 2}\n".encode()
                    observations[(compiler_kind, mode, index)] = observed.stderr
        for index in range(len(cases)):
            baseline = observations[("reference", "debug", index)]
            assert observations[("reference", "release", index)] == baseline
            for mode in ("debug", "release", "ubsan"):
                assert observations[("seed", mode, index)] == baseline
                self.cases += 1
        (self.workspace / "trap-cases.json").write_text(json.dumps(cases, indent=2) + "\n")

    def bool_oracle(self, seedc):
        cases = []
        for left in (False, True):
            for right in (False, True):
                for operator, expected in (("&&", left and right), ("||", left or right),
                                           ("==", left == right), ("!=", left != right)):
                    cases.append((f"{str(left).lower()} {operator} {str(right).lower()}", expected))
        for value in (False, True):
            cases.append((f"!{str(value).lower()}", not value))
        edges = [-9223372036854775808, -2147483648, -1, 0, 1, 2147483647, 9223372036854775807]
        for left in edges:
            for right in edges:
                for operator, expected in (("<", left < right), ("<=", left <= right),
                                           (">", left > right), (">=", left >= right),
                                           ("==", left == right), ("!=", left != right)):
                    cases.append((f"{left} {operator} {right}", expected))
        # The seed's function limit is 128; split the oracle without reducing inputs.
        for batch_start in range(0, len(cases), 100):
            batch = cases[batch_start:batch_start + 100]
            name = f"bool-oracle-{batch_start}"
            source = self.write_source(name, "module bool_oracle;\n" + "\n".join(
                f"fn probe_{index}() -> Bool {{ return {expression}; }}" for index, (expression, _) in enumerate(batch))
                + "\nfn main() -> I32 { return 0; }\n")
            generated = self.emit(seedc, source, self.workspace / (name + ".c"))
            reference = self.workspace / (name + "-reference")
            self.run([self.args.compiler, "build", source, "-o", reference, "--cc", self.args.cc], timeout=60)
            expected_output = "".join(f"{int(expected)}\n" for _, expected in batch).encode()
            for compiler_kind, included, prefix in (("seed", generated, "f"), ("reference", Path(str(reference) + ".c"), "l001_fn_probe_")):
                wrapper = self.workspace / (name + "-" + compiler_kind + "-wrapper.c")
                wrapper.write_text('#define main original_entry\n#include "' + included.name + '"\n#undef main\n'
                                   'int main(void) {\n' + "".join(f'printf("%d\\n", (int){prefix}{index}());\n'
                                                                    for index in range(len(batch))) + 'return 0; }\n')
                modes = ("debug", "release", "ubsan") if compiler_kind == "seed" else ("debug", "release")
                for mode in modes:
                    executable = self.workspace / (name + "-" + compiler_kind + "-" + mode)
                    self.native(wrapper, executable, mode)
                    observed = self.run([executable], timeout=5)
                    assert observed.stdout == expected_output and not observed.stderr
            self.cases += len(batch) * 3

    def exercise(self):
        experiment = self.root / "experiments/seed-compiler"
        seed_binaries = []
        for mode in ("debug", "release"):
            seedc = self.workspace / ("seedc-" + mode)
            flags = ["--release"] if mode == "release" else []
            self.run([self.args.compiler, "build", experiment, "-o", seedc, "--cc", self.args.cc, *flags], timeout=120)
            metadata = json.loads(Path(str(seedc) + ".build.json").read_text())
            assert metadata["profile"] == mode, metadata
            seed_binaries.append(seedc)
            self.cases += 1
        seedc = seed_binaries[1]
        sample = experiment / "examples/arithmetic.l001"
        deterministic = []
        for index, binary in enumerate(seed_binaries):
            path = self.emit(binary, sample, self.workspace / f"deterministic-{index}.c")
            deterministic.append(path.read_bytes())
        assert deterministic[0] == deterministic[1]
        self.cases += 1
        branching = experiment / "examples/branching.l001"
        deterministic_branch = [self.emit(binary, branching, self.workspace / f"branch-bootstrap-{index}.c").read_bytes()
                                for index, binary in enumerate(seed_binaries)]
        assert deterministic_branch[0] == deterministic_branch[1]
        self.cases += 1
        functional = {
            "precedence": ("fn main() -> I32 { return 2 + 3 * 4 - 8 / 2; }", 10),
            "associativity": ("fn main() -> I32 { return 20 - 8 - 2; }", 10),
            "group_negation": ("fn main() -> I32 { return -(3 + 4) + 10; }", 3),
            "forward": ("fn main() -> I32 { return twice(21); } fn twice(x: I32) -> I32 { return x * 2; }", 42),
            "nested_calls": ("fn add(a: I32,b: I32) -> I32 { return a+b; } fn main() -> I32 { return add(add(1,2),add(3,4)); }", 10),
            "locals": ("fn main() -> I32 { var answer: I32 = 20; let increment: I32 = 22; answer = answer + increment; return answer; }", 42),
            "c_names": ("fn printf(a: I32) -> I32 { let int: I32 = a; return int; } fn main() -> I32 { return printf(42); }", 42),
            "unicode_comment": ("// snowman: \u2603\nfn main() -> I32 { return 42; } // caf\u00e9", 42),
            "bool_interface": ("fn flip(flag: Bool) -> Bool { return !flag; } fn main() -> I32 { let yes: Bool = flip(false); if yes { return 42; } else { return 0; } }", 42),
            "branch_assignment": ("fn main() -> I32 { var x: I32 = 1; if false { x = 9; } else { x = 42; } return x; }", 42),
            "branch_fallthrough": ("fn main() -> I32 { if false { return 9; } return 42; }", 42),
            "else_if": ("fn main() -> I32 { let x: I32 = 2; if x == 1 { return 9; } else if x >= 2 { return 42; } else { return 0; } }", 42),
            "disjoint_scope": ("fn main() -> I32 { var answer: I32 = 0; { let x: I32 = 20; answer = x; } { let x: I32 = 22; answer = answer + x; } return answer; }", 42),
            "disjoint_branch": ("fn main() -> I32 { var answer: I32 = 0; if true { let x: I32 = 42; answer = x; } else { let x: I32 = 1; answer = x; } return answer; }", 42),
            "nested_return": ("fn main() -> I32 { { if true { return 42; } else { return 0; } } }", 42),
            "precedence_bool": ("fn main() -> I32 { if false || true && !false && 1 + 2 * 3 < 8 == true { return 42; } else { return 0; } }", 42),
            "i32_comparison": ("fn cmp(x: I32) -> Bool { return 2147483647 >= x && x > -2147483648; } fn main() -> I32 { if cmp(42) { return 42; } else { return 0; } }", 42),
            "recursive": ("fn fib(n: I32) -> I32 { if n <= 1 { return n; } return fib(n - 1) + fib(n - 2); } fn main() -> I32 { return fib(10); }", 55),
            "mutual_recursive": ("fn even(n: I32) -> Bool { if n == 0 { return true; } return odd(n - 1); } fn odd(n: I32) -> Bool { if n == 0 { return false; } return even(n - 1); } fn main() -> I32 { if even(10) && odd(9) { return 42; } else { return 0; } }", 42),
        }
        for name, (body, status) in functional.items():
            self.differential(seedc, name, "module probe;\n" + body + "\n", status)
        self.differential(seedc, "branching_example", (experiment / "examples/branching.l001").read_text(), 42)
        oracle_c = self.oracle(seedc, "numeric")
        self.run([seed_binaries[0], self.workspace / "numeric.l001", self.workspace / "numeric-debug-bootstrap.c"])
        assert oracle_c.read_bytes() == (self.workspace / "numeric-debug-bootstrap.c").read_bytes()
        self.cases += 1
        self.trap_matrix(seedc)
        self.bool_oracle(seedc)
        order = ("module order;\nfn first() -> I32 { return 1 / 0; }\n"
                 "fn second() -> I32 { return 2147483647 + 1; }\n"
                 "fn add(a: I32,b: I32) -> I32 { return a+b; }\n")
        self.differential(seedc, "argument_order", order + "fn main() -> I32 { return add(first(),second()); }\n", 101)
        self.differential(seedc, "operand_order", order + "fn main() -> I32 { return first() + second(); }\n", 101)
        for name, expression, status in (("skip_and", "false && bad()", 42),
                                          ("skip_or", "true || bad()", 42),
                                          ("run_and", "true && bad()", 101),
                                          ("run_or", "false || bad()", 101)):
            body = ("module short_circuit;\nfn bad() -> Bool { let x: I32 = 1 / 0; return true; }\n"
                    f"fn main() -> I32 {{ let flag: Bool = {expression}; return 42; }}\n")
            self.differential(seedc, name, body, status)
        self.differential(seedc, "skip_if", "module skip;\nfn main() -> I32 { if true { return 42; } else { return 1 / 0; } }\n", 42)
        self.differential(seedc, "skip_else", "module skip;\nfn main() -> I32 { if false { return 1 / 0; } else { return 42; } }\n", 42)
        for name, body in (("comparison_order", "if first() < second() { return 1; } else { return 0; }"),
                            ("condition_order", "if first() == 0 && second() == 0 { return 1; } else { return 0; }")):
            self.differential(seedc, name, order + f"fn main() -> I32 {{ {body} }}\n", 101)
        invalid = [
            ("missing_semicolon", "fn main() -> I32 { return 0 }", 3, "}", True),
            ("unknown_name", "fn main() -> I32 { return unknown; }", 5, "unknown", True),
            ("self_initializer", "fn main() -> I32 { let x: I32 = x; return 0; }", 5, "x", True),
            ("shadow", "fn f(x: I32) -> I32 { let x: I32 = 1; return x; } fn main() -> I32 { return 0; }", 5, "x", True),
            ("duplicate_function", "fn main() -> I32 { return 0; } fn main() -> I32 { return 0; }", 5, "main", True),
            ("duplicate_parameter", "fn f(x: I32,x: I32) -> I32 { return x; } fn main() -> I32 { return 0; }", 5, "x", True),
            ("immutable", "fn main() -> I32 { let x: I32 = 1; x = 2; return x; }", 6, "x", True),
            ("missing_return", "fn main() -> I32 { let x: I32 = 0; }", 6, "main", True),
            ("unreachable", "fn main() -> I32 { return 0; return 1; }", 6, "return", True),
            ("bad_main", "fn main(x: I32) -> I32 { return x; }", 4, "main", True),
            ("no_main", "fn f() -> I32 { return 0; }", 6, "", True),
            ("arity", "fn f(x: I32) -> I32 { return x; } fn main() -> I32 { return f(); }", 4, "f", True),
            ("widening", "fn main() -> I32 { let x: I32 = 1; let y: I64 = x; return 0; }", 4, "x", True),
            ("call_type", "fn f() -> I64 { return 1; } fn main() -> I32 { return f(); }", 4, "f", True),
            ("i32_range", "fn main() -> I32 { return 2147483648; }", 2, "2147483648", True),
            ("i32_negative_range", "fn main() -> I32 { return -2147483649; }", 2, "2147483649", True),
            ("i64_range", "fn f() -> I64 { return 9223372036854775808; } fn main() -> I32 { return 0; }", 2, "9223372036854775808", True),
            ("huge_literal", "fn main() -> I32 { return 999999999999999999999999999999999999999; }", 2, "999999999999999999999999999999999999999", True),
            ("future", "fn main() -> I32 { let verify: I32 = 0; return verify; }", 7, "verify", True),
            ("reserved_type", "fn main() -> I32 { let Bool: I32 = 0; return Bool; }", 7, "Bool", True),
            ("missing_initializer", "fn main() -> I32 { let x: I32; return 0; }", 3, ";", True),
            ("while_unsupported", "fn main() -> I32 { while false { return 1; } return 0; }", 7, "while", False),
            ("if_expression_unsupported", "fn main() -> I32 { return if true { 1 } else { 0 }; }", 7, "if", False),
            ("pub_unsupported", "pub fn main() -> I32 { return 0; }", 7, "pub", False),
            ("condition_type", "fn main() -> I32 { if 1 { return 1; } else { return 0; } }", 4, "1", True),
            ("bool_arithmetic", "fn main() -> I32 { let x: Bool = true + false; return 0; }", 4, "+", True),
            ("bool_negation", "fn main() -> I32 { let x: Bool = -true; return 0; }", 4, "-", True),
            ("integer_not", "fn main() -> I32 { let x: Bool = !1; return 0; }", 4, "1", True),
            ("bool_ordering", "fn main() -> I32 { let x: Bool = true < false; return 0; }", 4, "<", True),
            ("comparison_types", "fn main() -> I32 { let x: I32 = 1; let y: I64 = 1; if x < y { return 1; } else { return 0; } }", 4, "y", True),
            ("bool_equality_type", "fn main() -> I32 { let x: Bool = true == 1; return 0; }", 4, "1", True),
            ("comparison_chain", "fn main() -> I32 { if 1 < 2 < 3 { return 1; } else { return 0; } }", 3, "<", True),
            ("branch_missing_return", "fn main() -> I32 { if true { return 1; } }", 6, "main", True),
            ("branch_unreachable", "fn main() -> I32 { if true { return 1; } else { return 0; } return 2; }", 6, "return", True),
            ("branch_escape", "fn main() -> I32 { if true { let x: I32 = 1; } return x; }", 5, "x", True),
            ("branch_shadow", "fn main() -> I32 { let x: I32 = 0; if true { let x: I32 = 1; } return x; }", 5, "x", True),
            ("skipped_unknown", "fn main() -> I32 { if false && unknown() { return 1; } else { return 0; } }", 5, "unknown", True),
            ("bad_else", "fn main() -> I32 { if true { return 1; } else return 0; }", 3, "return", True),
            ("hex_unsupported", "fn main() -> I32 { return 0x2a; }", 7, "0x", False),
            ("underscore_unsupported", "fn main() -> I32 { return 4_2; }", 7, "4_", False),
            ("float_unsupported", "fn main() -> I32 { let x: F64 = 1.5; return 0; }", 7, "1.", False),
        ]
        for name, body, code, focus, reference_rejects in invalid:
            self.negative(seedc, name, "module invalid;\n" + body, code, focus, reference_rejects)
        self.negative(seedc, "empty", "", 3, "")
        self.negative(seedc, "truncated", "module truncated; fn main() -> I32 { return", 3, "")
        self.negative(seedc, "qualified_module", "module a.b; fn main() -> I32 { return 0; }", 7, ".", False)
        self.negative(seedc, "nest_limit", "module nested; fn main() -> I32 { return " + "(" * 80 + "1" + ")" * 80 + "; }", 8, reference_rejects=False)
        self.negative(seedc, "block_limit", "module nested; fn main() -> I32 { " + "{" * 80 + "return 0;" + "}" * 81, 8, "{", False)
        self.negative(seedc, "truncated_branch", "module truncated; fn main() -> I32 { if true { return 1; } else {", 3, "")
        self.negative(seedc, "token_limit", "+" * 17000, 8, "+", reference_rejects=False)
        self.negative(seedc, "node_limit", "module nodes; fn main() -> I32 { return " + "+".join(["1"] * 4500) + "; }", 8, reference_rejects=False)
        self.negative(seedc, "function_limit", "module funcs; " + " ".join(f"fn f{i}() -> I32 {{ return 0; }}" for i in range(129)), 8, "fn", False)
        self.negative(seedc, "parameter_limit", "module params; fn f(" + ",".join(f"p{i}: I32" for i in range(33)) + ") -> I32 { return 0; } fn main() -> I32 { return 0; }", 8, "p32", False)
        for name, data, message in (("invalid_utf8", b"module invalid; //\xff\n", b"SC-UTF8"),
                                    ("file_limit", b" " * 65537, b"SC-LIMIT")):
            source = self.write_source(name, data)
            output = self.workspace / (name + ".c")
            diagnostic = self.run([seedc, source, output], expected=1)
            assert message in diagnostic.stderr and not diagnostic.stdout and not output.exists()
            self.cases += 1
        rng = random.Random(self.seed)
        for index in range(32):
            data = bytes(rng.choice(b"abcdef0123{}();+-/* \n") for _ in range(rng.randrange(0, 200))) + b"\n@"
            self.negative(seedc, f"malformed-{index}", data, 7, reference_rejects=False)
        self.driver_checks(seedc, sample)
        assert not self.run([seedc, sample, self.workspace / "missing-parent/program.c"], expected=2).stdout
        self.cases += 1
        for arguments, message in (([], b"usage:"), ([self.workspace / "missing.l001", self.workspace / "out.c"], b"SC-IO"),
                                   ([sample, sample], b"SC-IO"), ([sample, self.workspace / "deterministic-0.c"], b"SC-IO")):
            before = sha256(sample)
            diagnostic = self.run([seedc, *arguments], expected=2)
            assert message in diagnostic.stderr and sha256(sample) == before
            self.cases += 1

    def driver_checks(self, seedc, sample):
        driver = self.root / "experiments/seed-compiler/driver.py"
        spaced = self.workspace / "path with spaces"
        spaced.mkdir()
        source = spaced / "arithmetic \u00e9.l001"
        source.write_bytes(sample.read_bytes())
        emitted = spaced / "emitted.c"
        command = [sys.executable, driver, source, "--seedc", seedc]
        self.run([*command, "-o", emitted, "--emit-only"])
        assert emitted.is_file()
        self.cases += 1
        native = spaced / "answer"
        self.run([*command, "-o", native, "--cc", self.args.cc, "--release"])
        self.run([native], expected=42)
        self.cases += 1
        for output in (source, native):
            before = sha256(output)
            self.run([*command, "-o", output], expected=2)
            assert sha256(output) == before
            self.cases += 1
        alias = spaced / "source-alias"
        alias.symlink_to(source)
        self.run([*command, "-o", alias], expected=2)
        assert sha256(source) == sha256(sample)
        self.cases += 1
        self.run([*command, "-o", spaced / "missing-tool", "--cc", "l001-does-not-exist"], expected=2)
        assert not (spaced / "missing-tool").exists()
        self.cases += 1
        self.run([*command, "-o", spaced / "failed-tool", "--cc", "/bin/false"], expected=3)
        assert not (spaced / "failed-tool").exists()
        self.cases += 1


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--workspace", type=Path, required=True)
    parser.add_argument("--compiler", type=Path, required=True)
    parser.add_argument("--cc", required=True)
    suite = Suite(parser.parse_args())
    passed = False
    try:
        suite.run([suite.args.cc, "--version"])
        suite.run([suite.args.compiler, "version"])
        suite.exercise()
        passed = True
    finally:
        source = suite.root / "experiments/seed-compiler/src/main.l001"
        report = {"version": 1, "passed": passed, "seed": suite.seed, "cases": suite.cases,
                  "sourceSha256": sha256(source), "bootstrapCompilerSha256": sha256(suite.args.compiler),
                  "backend": suite.args.cc, "host": platform.platform(), "python": sys.version,
                  "seconds": time.monotonic() - suite.started,
                  "artifacts": {str(path.relative_to(suite.workspace)): sha256(path)
                                for path in sorted(suite.workspace.rglob("*"))
                                if path.is_file() and path.name != "report.json"},
                  "experimentInputs": {str(path.relative_to(suite.root)): sha256(path)
                                       for path in sorted((suite.root / "experiments/seed-compiler").rglob("*"))
                                       if path.is_file() and "__pycache__" not in path.parts},
                  "commands": suite.commands,
                  "scope": "Linux local seed compiler experiment; no full self-hosting or Windows acceptance claim"}
        (suite.workspace / "report.json").write_text(json.dumps(report, indent=2) + "\n")
    assert suite.cases > 0
    print(f"Seed compiler evidence: {suite.workspace}/report.json")
    print(f"L001_CASES={suite.cases}")


if __name__ == "__main__":
    main()
