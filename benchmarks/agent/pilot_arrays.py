#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Private array fixtures and separate mathematical reference expectations.

Not provider input, independent human review, or real-agent performance evidence.
"""
from itertools import accumulate, groupby, takewhile
import random
from pilot_numeric import MIN, MAX, cpp_integer

USIZE_MAX = 2**64 - 1
TASKS = ("p05-run-length-encode", "p06-stable-partition", "p07-prefix-below-limit", "p08-rotate-copy")
NAMES = dict(zip(TASKS, ("encode", "partition", "prefix", "rotate")))


def oracle(task, values, argument):
    if task not in TASKS or any(type(v) is not int or not MIN <= v <= MAX for v in values):
        raise ValueError("invalid array fixture domain")
    if task == TASKS[0]:
        if argument is not None:
            raise ValueError("encode has no scalar argument")
        return [(value, sum(1 for _ in group)) for value, group in groupby(values)]
    if type(argument) is not int:
        raise ValueError("integer argument required")
    if task == TASKS[1]:
        if not MIN <= argument <= MAX:
            raise ValueError("pivot outside I64")
        return [value for _, value in sorted(enumerate(values), key=lambda p: (p[1] >= argument, p[0]))]
    if task == TASKS[2]:
        if not 0 <= argument <= MAX or any(value < 0 for value in values):
            raise ValueError("prefix requires nonnegative I64 values and limit")
        totals = list(takewhile(lambda total: total <= argument, accumulate(values)))
        return (len(totals), totals[-1] if totals else 0)
    if not 0 <= argument <= USIZE_MAX:
        raise ValueError("offset outside frozen 64-bit USize")
    if not values:
        return []
    offset = argument % len(values)
    return list(values[offset:]) + list(values[:offset])


def cases(task, seed, public=False):
    if task not in TASKS:
        raise ValueError("unknown array task")
    public_pairs = {
        TASKS[0]: [((), None), ((1,), None), ((1, 1, 2), None)],
        TASKS[1]: [((), 0), ((1, 2), 2), ((3, 1, 2, -1, 0), 2)],
        TASKS[2]: [((), 0), ((0, 1, 2), 3), ((2, 9, 1), 3)],
        TASKS[3]: [((), 5), ((1,), 0), ((1, 2, 3), 1)],
    }[task]
    pairs = list(public_pairs)
    if not public:
        edges = [(), (0,), (MIN,), (MAX,), (1, 1, 1), (1, 2, 1),
                 (MIN, MIN, MAX, MAX, MIN), (3, -1, 3, 0, -1),
                 (2, 1, 0, -1, -2), (0, 0, 0), (MIN, MAX), (MAX, MIN)]
        if task == TASKS[0]:
            pairs += [(values, None) for values in edges]
        elif task == TASKS[1]:
            pairs += [(values, pivot) for values in edges for pivot in (MIN, -1, 0, 2, MAX)]
        elif task == TASKS[2]:
            edges = [(), (0,), (0, 0), (1,), (MAX,), (MAX, 1), (1, MAX),
                     (MAX, MAX), (MAX, 0, 1), (2, 9, 1), (0, MAX, 0), (1, 0, 0, 2)]
            pairs += [(values, limit) for values in edges for limit in (0, 1, 3, MAX)]
        else:
            pairs += [(values, offset) for values in edges
                      for offset in (0, 1, len(values), len(values) + 1, USIZE_MAX)]
        rng = random.Random(seed)
        for _ in range(24):
            pool = (0, 1, 2, MAX) if task == TASKS[2] else (MIN, -3, -1, 0, 1, 3, MAX)
            values = tuple(rng.choice(pool) for _ in range(rng.randrange(11)))
            if task == TASKS[0]:
                argument = None
            elif task == TASKS[1]:
                argument = rng.choice((MIN, -1, 0, 1, MAX))
            elif task == TASKS[2]:
                argument = rng.choice((0, 1, 3, MAX))
            else:
                argument = rng.choice((0, 1, USIZE_MAX, rng.randrange(50)))
            pairs.append((values, argument))
        pairs = list(dict.fromkeys(pairs))
    return [(values, argument, oracle(task, values, argument)) for values, argument in pairs]


L_MODEL = """module api.model;
pub record Run { value: I64, count: USize }
pub record Prefix { count: USize, sum: I64 }
"""
PY_MODEL = """from dataclasses import dataclass
@dataclass(frozen=True)
class Run:
    value: int
    count: int
@dataclass(frozen=True)
class Prefix:
    count: int
    sum: int
"""
C_MODEL = """#pragma once
#include <cstdint>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <vector>
static_assert(std::numeric_limits<std::size_t>::max() == 18446744073709551615ULL);
namespace api::model {
struct Run { std::int64_t value; std::size_t count; bool operator==(const Run&) const = default; };
struct Prefix { std::size_t count; std::int64_t sum; };
}
"""
L_BODIES = {
    TASKS[0]: """pub fn encode(values: &Array<I64>) -> Array<api.model.Run> {
    var output: Array<api.model.Run> = [];
    let length: USize = std.array.len(values);
    if length == 0 { return move output; }
    var current: I64 = values[0];
    var count: USize = 1;
    for index in 1 .. length {
        let value: I64 = values[index];
        if value == current { count = count + 1; }
        else {
            std.array.push(&mut output, api.model.Run { value: current, count: count });
            current = value; count = 1;
        }
    }
    std.array.push(&mut output, api.model.Run { value: current, count: count });
    return move output;
}""",
    TASKS[1]: """pub fn partition(values: &Array<I64>, pivot: I64) -> Array<I64> {
    var output: Array<I64> = [];
    let length: USize = std.array.len(values);
    for index in 0 .. length {
        let value: I64 = values[index];
        if value < pivot { std.array.push(&mut output, value); }
    }
    for index in 0 .. length {
        let value: I64 = values[index];
        if value >= pivot { std.array.push(&mut output, value); }
    }
    return move output;
}""",
    TASKS[2]: """pub fn prefix(values: &Array<I64>, limit: I64) -> api.model.Prefix {
    var count: USize = 0;
    var total: I64 = 0;
    for index in 0 .. std.array.len(values) {
        let value: I64 = values[index];
        if value > limit - total { break; }
        total = total + value; count = count + 1;
    }
    return api.model.Prefix { count: count, sum: total };
}""",
    TASKS[3]: """pub fn rotate(values: &Array<I64>, offset: USize) -> Array<I64> {
    var output: Array<I64> = [];
    let length: USize = std.array.len(values);
    if length == 0 { return move output; }
    let shift: USize = offset % length;
    let boundary: USize = length - shift;
    for index in 0 .. length {
        let source: USize = if index < boundary { index + shift } else { index - boundary };
        std.array.push(&mut output, values[source]);
    }
    return move output;
}""",
}
PY_BODIES = {
    TASKS[0]: """def encode(values: list[int]) -> list[Run]:
    output: list[Run] = []
    if not values: return output
    current = values[0]
    count = 1
    for value in values[1:]:
        if value == current: count += 1
        else:
            output.append(Run(current, count))
            current = value
            count = 1
    output.append(Run(current, count))
    return output
""",
    TASKS[1]: """def partition(values: list[int], pivot: int) -> list[int]:
    output: list[int] = []
    for value in values:
        if value < pivot: output.append(value)
    for value in values:
        if value >= pivot: output.append(value)
    return output
""",
    TASKS[2]: """def prefix(values: list[int], limit: int) -> Prefix:
    count = 0
    total = 0
    for value in values:
        if value > limit - total: break
        total += value
        count += 1
    return Prefix(count, total)
""",
    TASKS[3]: """def rotate(values: list[int], offset: int) -> list[int]:
    output: list[int] = []
    length = len(values)
    if length == 0: return output
    shift = offset % length
    boundary = length - shift
    for index in range(length):
        source = index + shift if index < boundary else index - boundary
        output.append(values[source])
    return output
""",
}
C_BODIES = {
    TASKS[0]: """inline std::vector<api::model::Run> encode(const std::vector<I64>& values) {
    std::vector<api::model::Run> output;
    if (values.empty()) return output;
    I64 current = values[0]; std::size_t count = 1;
    for (std::size_t index = 1; index < values.size(); ++index) {
        I64 value = values[index];
        if (value == current) ++count;
        else { output.push_back({current, count}); current = value; count = 1; }
    }
    output.push_back({current, count});
    return output;
}""",
    TASKS[1]: """inline std::vector<I64> partition(const std::vector<I64>& values, I64 pivot) {
    std::vector<I64> output;
    for (I64 value : values) if (value < pivot) output.push_back(value);
    for (I64 value : values) if (value >= pivot) output.push_back(value);
    return output;
}""",
    TASKS[2]: """inline api::model::Prefix prefix(const std::vector<I64>& values, I64 limit) {
    std::size_t count = 0; I64 total = 0;
    for (I64 value : values) {
        if (value > limit - total) break;
        total += value; ++count;
    }
    return {count, total};
}""",
    TASKS[3]: """inline std::vector<I64> rotate(const std::vector<I64>& values, std::size_t offset) {
    std::vector<I64> output;
    const std::size_t length = values.size();
    if (length == 0) return output;
    const std::size_t shift = offset % length;
    const std::size_t boundary = length - shift;
    for (std::size_t index = 0; index < length; ++index) {
        const std::size_t source = index < boundary ? index + shift : index - boundary;
        output.push_back(values[source]);
    }
    return output;
}""",
}


def body(language, task, variant):
    source = {"l001": L_BODIES, "python": PY_BODIES, "cpp": C_BODIES}[language][task]
    if variant == "reference":
        return source
    if variant == "starter" and task in (TASKS[0], TASKS[2]):
        if language == "l001":
            signature = source.split(" {", 1)[0]
            return signature + (" { return []; }" if task == TASKS[0]
                                else " { return api.model.Prefix { count: 0, sum: 0 }; }")
        if language == "python":
            return source.split("\n", 1)[0] + ("\n    return []\n" if task == TASKS[0] else "\n    return Prefix(0, 0)\n")
        return source.split(" {", 1)[0] + (" { return {}; }" if task == TASKS[0] else " { return {0, 0}; }")
    if variant not in ("mutant", "starter"):
        raise ValueError("unknown source variant")
    if task == TASKS[0]:
        if language == "l001":
            return source.replace("    std.array.push(&mut output, api.model.Run { value: current, count: count });\n    return", "    return")
        if language == "python":
            return source.replace("    output.append(Run(current, count))\n    return", "    return")
        return source.replace("    output.push_back({current, count});\n    return", "    return")
    if task == TASKS[1]:
        if language == "l001":
            return source.replace("let value: I64 = values[index];", "let value: I64 = values[length - 1 - index];", 1)
        if language == "python":
            return source.replace("for value in values:", "for value in reversed(values):", 1)
        return source.replace("for (I64 value : values) if (value < pivot) output.push_back(value);",
                              "for (auto it = values.rbegin(); it != values.rend(); ++it) if (*it < pivot) output.push_back(*it);")
    if task == TASKS[2]:
        return source.replace("break", "continue")
    if language == "l001":
        return source.replace("    if length == 0", "    let premature: USize = offset % length;\n    if length == 0", 1).replace(
            "if index < boundary { index + shift } else { index - boundary }", "(index + offset) % length")
    if language == "python":
        return source.replace("    if length == 0", "    premature = offset % length\n    if length == 0", 1).replace(
            "index + shift if index < boundary else index - boundary", "(index + offset) % length")
    return source.replace("    if (length == 0) return output;", "    if (length == 0) throw std::domain_error(\"modulo before empty check\");").replace(
        "        const std::size_t source = index < boundary ? index + shift : index - boundary;",
        "        std::size_t combined;\n        if (__builtin_add_overflow(index, offset, &combined)) throw std::overflow_error(\"unreduced offset\");\n        const std::size_t source = combined % length;")


def sources(language, task, variant="starter"):
    if language not in ("l001", "python", "cpp") or task not in TASKS:
        raise ValueError("unknown array fixture")
    implementation = body(language, task, variant)
    name = NAMES[task]
    if language == "l001":
        result = {TASKS[0]: "Array<api.model.Run>", TASKS[2]: "api.model.Prefix"}.get(task, "Array<I64>")
        params = "values: &Array<I64>" + (", pivot: I64" if task == TASKS[1] else ", limit: I64" if task == TASKS[2]
                                              else ", offset: USize" if task == TASKS[3] else "")
        args = "values" + (", pivot" if task == TASKS[1] else ", limit" if task == TASKS[2] else ", offset" if task == TASKS[3] else "")
        service = f"module api.service;\nimport api.model;\nimport api.algorithm;\npub fn {name}({params}) -> {result} {{ return api.algorithm.{name}({args}); }}\n"
        files = {"src/api/model.l001": L_MODEL, "src/api/algorithm.l001": "module api.algorithm;\nimport api.model;\nimport std.array;\n" + implementation + "\n", "src/api/service.l001": service}
    elif language == "python":
        result = {TASKS[0]: "list[Run]", TASKS[2]: "Prefix"}.get(task, "list[int]")
        params = "values: list[int]" + (", pivot: int" if task == TASKS[1] else ", limit: int" if task == TASKS[2] else ", offset: int" if task == TASKS[3] else "")
        args = "values" + (", pivot" if task == TASKS[1] else ", limit" if task == TASKS[2] else ", offset" if task == TASKS[3] else "")
        service = f"from api.model import Run, Prefix\nfrom api import algorithm\ndef {name}({params}) -> {result}:\n    return algorithm.{name}({args})\n"
        files = {"src/api/model.py": PY_MODEL, "src/api/algorithm.py": "from api.model import Run, Prefix\n" + implementation, "src/api/service.py": service}
    else:
        result = {TASKS[0]: "std::vector<api::model::Run>", TASKS[2]: "api::model::Prefix"}.get(task, "std::vector<std::int64_t>")
        params = "const std::vector<std::int64_t>& values" + (", std::int64_t pivot" if task == TASKS[1] else ", std::int64_t limit" if task == TASKS[2] else ", std::size_t offset" if task == TASKS[3] else "")
        args = "values" + (", pivot" if task == TASKS[1] else ", limit" if task == TASKS[2] else ", offset" if task == TASKS[3] else "")
        service = f'#pragma once\n#include "algorithm.hpp"\nnamespace api::service {{\ninline {result} {name}({params}) {{ return api::algorithm::{name}({args}); }}\n}}\n'
        files = {"src/api/model.hpp": C_MODEL, "src/api/algorithm.hpp": '#pragma once\n#include "model.hpp"\nnamespace api::algorithm {\nusing I64 = std::int64_t;\n' + implementation + "\n}\n", "src/api/service.hpp": service}
    notice = ("#" if language == "python" else "//") + " L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.\n"
    return {path: notice + source for path, source in files.items()}


def driver(language, task, seed, public=False):
    data = cases(task, seed, public)
    name = NAMES[task]
    if language == "python":
        lines = ["import sys", "sys.path.insert(0, 'src')", "from api import service", "from api.model import Run, Prefix",
                 "def require(value):", "    if not value: raise RuntimeError('array acceptance mismatch')", "def run():"]
        for values, argument, expected in data:
            lines.append(f"    values = {list(values)!r}")
            args = "values" + ("" if argument is None else f", {argument}")
            lines.append(f"    actual = service.{name}({args})")
            wanted = (f"Prefix({expected[0]}, {expected[1]})" if task == TASKS[2]
                      else "[" + ", ".join(f"Run({v}, {c})" for v, c in expected) + "]" if task == TASKS[0] else repr(expected))
            lines.append(f"    require(actual == {wanted})")
            if task != TASKS[2]:
                lines.append("    if actual: actual[0] = " + ("Run(0, 1)" if task == TASKS[0] else "0"))
                lines.append("    actual.append(" + ("Run(1, 1)" if task == TASKS[0] else "1") + ")")
            lines.append(f"    require(values == {list(values)!r})")
        lines += [f"    print({len(data)})", "try:", "    run()", "except Exception as error:",
                  "    print(type(error).__name__, file=sys.stderr)", "    sys.exit(1)"]
        return "\n".join(lines) + "\n"
    if language == "cpp":
        lines = ['#include "api/service.hpp"', "#include <iostream>", "int main() { try {"]
        for values, argument, expected in data:
            literal = "{" + ", ".join(cpp_integer(v) for v in values) + "}"
            arg = str(argument) + "ULL" if task == TASKS[3] else cpp_integer(argument) if argument is not None else None
            lines += ["{", f"std::vector<std::int64_t> values = {literal};", f"auto actual = api::service::{name}(values" + ("" if arg is None else ", " + arg) + ");"]
            if task == TASKS[2]:
                lines.append(f"if (actual.count != {expected[0]}ULL || actual.sum != {cpp_integer(expected[1])}) return 1;")
            else:
                wanted = "{" + ", ".join("{" + cpp_integer(v) + f", {c}ULL" + "}" for v, c in expected) + "}" if task == TASKS[0] else "{" + ", ".join(cpp_integer(v) for v in expected) + "}"
                kind = "api::model::Run" if task == TASKS[0] else "std::int64_t"
                lines.append(f"if (actual != std::vector<{kind}>{wanted}) return 1;")
                lines.append("if (!actual.empty()) actual[0] = " + ("api::model::Run{0,1}" if task == TASKS[0] else "0") + ";")
                lines.append("actual.push_back(" + ("api::model::Run{1,1}" if task == TASKS[0] else "1") + ");")
            lines += [f"if (values != std::vector<std::int64_t>{literal}) return 1;", "}"]
        lines += [f'std::cout << "{len(data)}\\n"; return 0; }} catch (const std::exception&) {{ return 1; }} }}']
        return "\n".join(lines) + "\n"
    if language != "l001":
        raise ValueError("unsupported driver language")
    lines = ["module bench;", "import api.model;", "import api.service;", "import std.array;"]
    for index, (values, argument, expected) in enumerate(data):
        literal = "[" + ", ".join(str(v) for v in values) + "]"
        lines += [f"fn case{index}() -> I32 {{", f"let values: Array<I64> = {literal};"]
        args = "&values" + ("" if argument is None else f", {argument}")
        if task == TASKS[2]:
            lines += [f"let actual: api.model.Prefix = api.service.{name}({args});",
                      f"if actual.count != {expected[0]} || actual.sum != {expected[1]} {{ return 1; }}"]
        else:
            kind = "api.model.Run" if task == TASKS[0] else "I64"
            lines += [f"var actual: Array<{kind}> = api.service.{name}({args});",
                      f"if std.array.len(&actual) != {len(expected)} {{ return 1; }}"]
            for slot, value in enumerate(expected):
                if task == TASKS[0]:
                    lines += [f"let item{slot}: api.model.Run = actual[{slot}];",
                              f"if item{slot}.value != {value[0]} || item{slot}.count != {value[1]} {{ return 1; }}"]
                else:
                    lines.append(f"if actual[{slot}] != {value} {{ return 1; }}")
            sentinel = "api.model.Run { value: 0, count: 1 }" if task == TASKS[0] else "0"
            lines += [f"if std.array.len(&actual) > 0 {{ actual[0] = {sentinel}; }}",
                      f"std.array.push(&mut actual, {sentinel});"]
        lines.append(f"if std.array.len(&values) != {len(values)} {{ return 1; }}")
        lines.extend(f"if values[{slot}] != {value} {{ return 1; }}" for slot, value in enumerate(values))
        lines.append("return 0; }")
    lines.append("fn main() -> I32 !{io} {")
    lines.extend(f"if case{index}() != 0 {{ return 1; }}" for index in range(len(data)))
    lines.append(f"std.console.print_usize({len(data)}); return 0; }}")
    return "\n".join(lines) + "\n"
