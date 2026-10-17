#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Reviewed public starters/contracts and independent, locally held test inputs."""
import json
from pathlib import Path
import random

ROOT = Path(__file__).resolve().parents[2]
LANGUAGES = ("l001", "python", "cpp")
TASKS = tuple(task["id"] for task in json.loads((ROOT / "benchmarks/agent/tasks.json").read_text())["tasks"])
CONTRACTS = {
    "scalar_checked_edges": "Implement clamp(x, low, high) returning low/high at the boundaries and x inside, and checked_step(x) returning None/empty optional at signed I8 maximum 127, otherwise x+1. Inputs respect the declared I64/I8 domains and low <= high.",
    "array_even_summary": "Implement even_summary(values), visiting the borrowed/input collection once, returning Summary(count, sum) for even values, including negative evens, without mutating input. Sum fits checked I64.",
    "sort_first_duplicate": "Implement first_sorted_index(values, needle): sort values ascending in place, then binary search for the first index equal to needle; None/empty optional means absent. Handle empty arrays, duplicates and full I64 values.",
    "file_text_count": "Implement text_byte_count(path): read as valid UTF-8, return the byte length including embedded NUL data, or IoError with the original host error code. Missing files and malformed UTF-8 are recoverable errors. Use the supplied UTF-8 read helper where applicable; reject embedded-NUL paths with EINVAL, not a truncated path.",
    "multimodule_i64_refactor": "Refactor Payload.value and forward(value) from named I32 to named I64 in BOTH supplied modules, preserving negative -> ParseError.Invalid and nonnegative -> Payload(value). Keep the public result API. Python must retain named I64 annotations; C++ must use actual 64-bit field/parameter types.",
    "repair_last_bounds": "Repair last_or_zero(values): return 0 for an empty input and its last element otherwise. Do not move, clone or mutate the input.",
    "packed_particle_simulation": "Implement simulate(steps) with an array/list/vector of Particle records, initially (position 0, velocity 1) and (position 10, velocity -2). Each step updates every position by its velocity, leaving velocity unchanged. Return the sum of final positions; small inputs fit I64. Implement the loop and record-array simulation, not only its closed-form answer.",
}

PY_SUPPORT = '''# Created by RavenFrostStudios.
from dataclasses import dataclass
@dataclass(frozen=True)
class IoError:
    code: int
def read_utf8(path: str) -> str | IoError:
    if "\\0" in path:
        return IoError(22)
    try:
        with open(path, "rb") as stream:
            payload = stream.read()
        return payload.decode("utf-8", "strict")
    except UnicodeDecodeError:
        return IoError(84)
    except OSError as error:
        return IoError(error.errno or 5)
'''

CPP_SUPPORT = '''// Created by RavenFrostStudios.
#pragma once
#include <cstdint>
#include <cstddef>
#include <optional>
#include <variant>
#include <string>
#include <vector>
#include <limits>
#include <stdexcept>
#include <fstream>
#include <iterator>
#include <cerrno>
namespace bench {
using I32 = std::int32_t;
using I64 = std::int64_t;
struct IoError { I64 code; };
template<class T, class E> using Result = std::variant<T, E>;
inline I64 checked_add(I64 a, I64 b) {
    I64 out;
    if (__builtin_add_overflow(a, b, &out)) throw std::overflow_error("I64 overflow");
    return out;
}
inline bool valid_utf8(const std::string& text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const auto c = static_cast<unsigned char>(text[i++]);
        if (c < 0x80) continue;
        unsigned count; unsigned low = 0x80; unsigned high = 0xbf;
        if (c >= 0xc2 && c <= 0xdf) count = 1;
        else if (c >= 0xe0 && c <= 0xef) {
            count = 2; if (c == 0xe0) low = 0xa0; if (c == 0xed) high = 0x9f;
        } else if (c >= 0xf0 && c <= 0xf4) {
            count = 3; if (c == 0xf0) low = 0x90; if (c == 0xf4) high = 0x8f;
        } else return false;
        if (text.size() - i < count) return false;
        for (unsigned j = 0; j < count; ++j) {
            const auto next = static_cast<unsigned char>(text[i++]);
            if (next < (j == 0 ? low : 0x80) || next > (j == 0 ? high : 0xbf)) return false;
        }
    }
    return true;
}
inline Result<std::string, IoError> read_utf8(const std::string& path) {
    if (path.find('\\0') != std::string::npos) return IoError{22};
    errno = 0;
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return IoError{errno ? errno : 5};
    std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (stream.bad()) return IoError{5};
    if (!valid_utf8(text)) return IoError{84};
    return text;
}
}
'''

PY_STARTERS = {
    "scalar_checked_edges": "def clamp(x: int, low: int, high: int) -> int:\n    return x\ndef checked_step(x: int) -> int | None:\n    return None\n",
    "array_even_summary": "from dataclasses import dataclass\n@dataclass(frozen=True)\nclass Summary:\n    count: int\n    sum: int\ndef even_summary(values: list[int]) -> Summary:\n    return Summary(0, 0)\n",
    "sort_first_duplicate": "def first_sorted_index(values: list[int], needle: int) -> int | None:\n    return None\n",
    "file_text_count": "from support import IoError, read_utf8\ndef text_byte_count(path: str) -> int | IoError:\n    return 0\n",
    "repair_last_bounds": "def last_or_zero(values: list[int]) -> int:\n    return values[len(values)]\n",
    "packed_particle_simulation": "from dataclasses import dataclass\n@dataclass\nclass Particle:\n    position: int\n    velocity: int\ndef simulate(steps: int) -> int:\n    return 0\n",
}
CPP_STARTERS = {
    "scalar_checked_edges": "inline bench::I64 clamp(bench::I64 x, bench::I64 low, bench::I64 high) { (void)low; (void)high; return x; }\ninline std::optional<std::int8_t> checked_step(std::int8_t x) { (void)x; return std::nullopt; }\n",
    "array_even_summary": "struct Summary { std::size_t count; bench::I64 sum; };\ninline Summary even_summary(const std::vector<bench::I64>& values) { (void)values; return {0, 0}; }\n",
    "sort_first_duplicate": "inline std::optional<std::size_t> first_sorted_index(std::vector<bench::I64>& values, bench::I64 needle) { (void)values; (void)needle; return std::nullopt; }\n",
    "file_text_count": "inline bench::Result<std::size_t, bench::IoError> text_byte_count(const std::string& path) { (void)path; return std::size_t{0}; }\n",
    "repair_last_bounds": "inline bench::I64 last_or_zero(const std::vector<bench::I64>& values) { return values.at(values.size()); }\n",
    "packed_particle_simulation": "struct Particle { bench::I64 position; bench::I64 velocity; };\ninline bench::I64 simulate(std::size_t steps) { (void)steps; return 0; }\n",
}


def sources(language, task):
    if language == "l001":
        manifest = json.loads((ROOT / "benchmarks/agent/tasks.json").read_text())
        entry = next(item for item in manifest["tasks"] if item["id"] == task)
        starter = ROOT / entry["starter"]
        return {str(path.relative_to(starter)): path.read_text() for path in sorted((starter / "src").rglob("*.l001"))}
    if task == "multimodule_i64_refactor":
        if language == "python":
            return {"src/api/model.py": "# Created by RavenFrostStudios.\nfrom dataclasses import dataclass\nfrom enum import Enum, auto\nfrom typing import NewType\nI32 = NewType('I32', int)\nI64 = NewType('I64', int)\n@dataclass(frozen=True)\nclass Payload:\n    value: I32\nclass ParseError(Enum):\n    Invalid = auto()\n",
                    "src/api/service.py": "# Created by RavenFrostStudios.\nfrom api.model import I32, I64, Payload, ParseError\ndef forward(value: I32) -> Payload | ParseError:\n    if value < 0:\n        return ParseError.Invalid\n    return Payload(value)\n"}
        return {"src/api/model.hpp": '#pragma once\n#include "support.hpp"\nnamespace api::model { struct Payload { bench::I32 value; }; enum class ParseError { Invalid }; }\n',
                "src/api/service.hpp": '#pragma once\n#include "model.hpp"\nnamespace api::service { inline bench::Result<api::model::Payload, api::model::ParseError> forward(bench::I32 value) { if (value < 0) return api::model::ParseError::Invalid; return api::model::Payload{value}; } }\n'}
    if language == "python":
        return {"src/task_impl.py": "# Created by RavenFrostStudios.\n" + PY_STARTERS[task]}
    if language == "cpp":
        return {"src/task_impl.hpp": '// Created by RavenFrostStudios.\n#pragma once\n#include "support.hpp"\n' + CPP_STARTERS[task]}
    raise ValueError("unsupported comparison language")


def reference(language):
    if language == "l001":
        return {"path": "benchmarks/agent/public-reference.md", "text": (ROOT / "benchmarks/agent/public-reference.md").read_text()}
    if language == "python":
        text = "Python 3.12, no third-party imports. I64-domain inputs are bounded plain integers; named I32/I64 NewType annotations are checked in the refactor task. Preserve starter APIs. A private driver supplies support.py below. UTF-8 decoding is strict; byte length is len(text.encode('utf-8')). No assertions as production guards.\n" + PY_SUPPORT
    else:
        text = "C++20, GCC, standard library only. Preserve starter APIs. Use bench::checked_add for checked I64 additions (no undefined signed overflow), checked indexing where needed, std::optional and bench::Result<T,E>. A private driver supplies support.hpp below. Types, borrowing and allocation guarantees differ from L001; this is an output-equivalence comparison, not a claim of equal language guarantees.\n" + CPP_SUPPORT
    return {"path": "reviewed-comparison-" + language, "text": text}


def prompt(language, task):
    return "Language: " + language + ". " + CONTRACTS[task] + " Preserve supplied paths and public API names; return all supplied source files. Do not add an entry point, acceptance tests, tools, packages or extra files."


def cases(task, seed):
    rng = random.Random(seed)
    if task == "scalar_checked_edges":
        return {"clamp": [(-8, 0, 10, 0), (0, 0, 10, 0), (7, 0, 10, 7), (11, 0, 10, 10),
                          (-(2**63), -(2**63), 2**63-1, -(2**63)), (2**63-1, -7, 8, 8)],
                "step": [(-128, -127), (126, 127), (127, None), (0, 1)]}
    if task == "array_even_summary":
        return [[], [1, 2, -4, 5, 6], [rng.randint(-100, 100) for _ in range(17)], [-2**63, 1]]
    if task == "sort_first_duplicate":
        return [([], 5), ([5, 1, 5, 3], 5), ([1, 3, 5, 5], 4), ([-2**63, 0, 2**63-1, 0], 0),
                ([rng.randint(-5, 5) for _ in range(19)], 3)]
    if task == "file_text_count":
        return [("good.txt", 4, None), ("unicode.txt", 7, None), ("empty.txt", 0, None),
                ("missing.txt", None, 2), ("bad.txt", None, 84), ("good.txt\0tail", None, 22)]
    if task == "multimodule_i64_refactor":
        return [0, 2**32, -7, -2**63, 2**63-1]
    if task == "repair_last_bounds":
        return [[], [-9], [3, 7, 11], [-2**63], [2**63-1]]
    return [0, 1, 5, 7, 10, 40]


def count_cases(task, seed):
    value = cases(task, seed)
    return sum(len(items) for items in value.values()) if isinstance(value, dict) else len(value)


def l001_driver(task, seed):
    data = cases(task, seed)
    imports = "import task_impl;" if task != "multimodule_i64_refactor" else "import api.model;\nimport api.service;"
    lines = ["module bench;", imports, "fn main() -> I32 !{io} {"]
    def check(expr):
        lines.append("if " + expr + " { return 1; }")
    def option(expr, expected, name):
        lines.append("let " + name + " = " + expr + ";")
        yes = "return 1;" if expected is None else "if value != " + str(expected) + " { return 1; }"
        no = "" if expected is None else "return 1;"
        lines.append("match " + name + " { Some(value) => { " + yes + " }, None => { " + no + " }, }")
    if task == "scalar_checked_edges":
        for x, low, high, expected in data["clamp"]:
            check(f"task_impl.clamp({x}, {low}, {high}) != {expected}")
        for index, (x, expected) in enumerate(data["step"]):
            option(f"task_impl.checked_step({x})", expected, "answer" + str(index))
    elif task in ("array_even_summary", "repair_last_bounds", "sort_first_duplicate"):
        for index, item in enumerate(data):
            values, needle = item if task == "sort_first_duplicate" else (item, None)
            name = "values" + str(index)
            lines.append(f"var {name}: Array<I64> = {values};")
            if task == "array_even_summary":
                lines.append(f"let result{index} = task_impl.even_summary(&{name});")
                check(f"result{index}.count != {sum(v % 2 == 0 for v in values)} || result{index}.sum != {sum(v for v in values if v % 2 == 0)}")
            elif task == "repair_last_bounds":
                check(f"task_impl.last_or_zero(&{name}) != {values[-1] if values else 0}")
            else:
                ordered = sorted(values)
                option(f"task_impl.first_sorted_index(&mut {name}, {needle})", ordered.index(needle) if needle in ordered else None, "answer" + str(index))
                values = ordered
            for at, value in enumerate(values):
                check(f"{name}[{at}] != {value}")
    elif task == "file_text_count":
        for index, (path, expected, code) in enumerate(data):
            literal = json.dumps(path).replace("\\u0000", "\\0")
            lines.append(f"let path{index} = {literal}; let answer{index} = task_impl.text_byte_count(&path{index});")
            ok = "return 1;" if code is not None else f"if value != {expected} {{ return 1; }}"
            error = "return 1;" if code is None else f"if error.code != {code} {{ return 1; }}"
            lines.append(f"match move answer{index} {{ Ok(value) => {{ {ok} }}, Err(error) => {{ {error} }}, }}")
    elif task == "multimodule_i64_refactor":
        for index, value in enumerate(data):
            lines.append(f"let answer{index} = api.service.forward({value});")
            ok = "return 1;" if value < 0 else f"if payload.value != {value} {{ return 1; }}"
            error = "return 1;" if value >= 0 else "match error { api.model.ParseError.Invalid => {}, }"
            lines.append(f"match answer{index} {{ Ok(payload) => {{ {ok} }}, Err(error) => {{ {error} }}, }}")
    else:
        for steps in data:
            check(f"task_impl.simulate({steps}) != {10-steps}")
    lines.extend([f"std.console.print_usize({count_cases(task, seed)});", "return 0;", "}"])
    return "\n".join(lines) + "\n"


def python_driver(task, seed):
    data = cases(task, seed)
    lines = ["import sys", "sys.path.insert(0, 'src')", "def require(value):\n    if not value: raise RuntimeError('hidden acceptance mismatch')"]
    if task == "multimodule_i64_refactor":
        lines += ["from api import model, service", "from typing import get_type_hints",
                  "require(get_type_hints(model.Payload)['value'] is model.I64)",
                  "require(get_type_hints(service.forward)['value'] is model.I64)"]
        for value in data:
            lines.append(f"answer = service.forward({value})")
            lines.append("require(answer is model.ParseError.Invalid)" if value < 0 else f"require(isinstance(answer, model.Payload) and answer.value == {value})")
    else:
        lines.append("import task_impl as impl")
        if task == "scalar_checked_edges":
            for x, low, high, expected in data["clamp"]:
                lines.append(f"require(impl.clamp({x}, {low}, {high}) == {expected})")
            for x, expected in data["step"]:
                lines.append(f"require(impl.checked_step({x}) == {expected!r})")
        elif task in ("array_even_summary", "repair_last_bounds", "sort_first_duplicate"):
            for item in data:
                values, needle = item if task == "sort_first_duplicate" else (item, None)
                lines.append(f"values = {values!r}")
                if task == "array_even_summary":
                    lines.extend(["answer = impl.even_summary(values)", f"require(answer.count == {sum(v%2==0 for v in values)} and answer.sum == {sum(v for v in values if v%2==0)})"])
                elif task == "repair_last_bounds":
                    lines.append(f"require(impl.last_or_zero(values) == {values[-1] if values else 0})")
                else:
                    ordered = sorted(values)
                    lines.append(f"require(impl.first_sorted_index(values, {needle}) == {ordered.index(needle) if needle in ordered else None!r})")
                    values = ordered
                lines.append(f"require(values == {values!r})")
        elif task == "file_text_count":
            lines.append("from support import IoError")
            for path, expected, code in data:
                lines.append(f"answer = impl.text_byte_count({path!r})")
                lines.append(f"require(isinstance(answer, IoError) and answer.code == {code})" if code is not None else f"require(type(answer) is int and answer == {expected})")
        else:
            for steps in data:
                lines.append(f"require(impl.simulate({steps}) == {10-steps})")
    lines.append(f"print({count_cases(task, seed)})")
    return "\n".join(lines) + "\n"


def cpp_integer(value):
    return "std::numeric_limits<bench::I64>::min()" if value == -2**63 else str(value) + "LL"


def cpp_driver(task, seed):
    data = cases(task, seed)
    header = "api/service.hpp" if task == "multimodule_i64_refactor" else "task_impl.hpp"
    lines = [f'#include "{header}"', "#include <type_traits>", "#include <iostream>", "int main() {"]
    def check(condition):
        lines.append("if (!(" + condition + ")) return 1;")
    if task == "multimodule_i64_refactor":
        lines += ["static_assert(std::is_same_v<decltype(api::model::Payload::value), bench::I64>);",
                  "static_assert(std::is_same_v<decltype(&api::service::forward), bench::Result<api::model::Payload, api::model::ParseError>(*)(bench::I64)>);"]
        for index, value in enumerate(data):
            lines.append(f"auto answer{index} = api::service::forward({cpp_integer(value)});")
            check(f"std::holds_alternative<api::model::ParseError>(answer{index}) && std::get<api::model::ParseError>(answer{index}) == api::model::ParseError::Invalid" if value < 0 else f"std::holds_alternative<api::model::Payload>(answer{index}) && std::get<api::model::Payload>(answer{index}).value == {cpp_integer(value)}")
    elif task == "scalar_checked_edges":
        for x, low, high, expected in data["clamp"]:
            check(f"clamp({cpp_integer(x)}, {cpp_integer(low)}, {cpp_integer(high)}) == {cpp_integer(expected)}")
        for x, expected in data["step"]:
            check(f"checked_step({x}) == " + ("std::nullopt" if expected is None else f"std::optional<std::int8_t>{{{expected}}}"))
    elif task in ("array_even_summary", "repair_last_bounds", "sort_first_duplicate"):
        for index, item in enumerate(data):
            values, needle = item if task == "sort_first_duplicate" else (item, None)
            name = "values" + str(index)
            lines.append(f"std::vector<bench::I64> {name} = {{" + ",".join(cpp_integer(v) for v in values) + "};")
            if task == "array_even_summary":
                lines.append(f"auto answer{index} = even_summary({name});")
                check(f"answer{index}.count == {sum(v%2==0 for v in values)} && answer{index}.sum == {cpp_integer(sum(v for v in values if v%2==0))}")
            elif task == "repair_last_bounds":
                check(f"last_or_zero({name}) == {cpp_integer(values[-1] if values else 0)}")
            else:
                ordered = sorted(values)
                expected = f"std::optional<std::size_t>{{{ordered.index(needle)}}}" if needle in ordered else "std::nullopt"
                check(f"first_sorted_index({name}, {cpp_integer(needle)}) == {expected}")
                values = ordered
            check(f"{name} == std::vector<bench::I64>{{" + ",".join(cpp_integer(v) for v in values) + "}")
    elif task == "file_text_count":
        for index, (path, expected, code) in enumerate(data):
            literal = json.dumps(path).replace("\\u0000", "\\0")
            lines.append(f"auto answer{index} = text_byte_count(std::string({literal}, {len(path)}));")
            check(f"std::holds_alternative<bench::IoError>(answer{index}) && std::get<bench::IoError>(answer{index}).code == {code}" if code is not None else f"std::holds_alternative<std::size_t>(answer{index}) && std::get<std::size_t>(answer{index}) == {expected}")
    else:
        for steps in data:
            check(f"simulate({steps}) == {cpp_integer(10-steps)}")
    lines += [f"std::cout << {count_cases(task, seed)} << '\\n';", "return 0;", "}"]
    return "\n".join(lines) + "\n"
