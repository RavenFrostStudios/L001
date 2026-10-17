#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Private numeric fixture definitions, references and mathematical oracles.

Never share this module with a provider. It is qualification infrastructure,
not evidence of real-agent performance or independent human review.
"""
import random

MIN = -(2**63)
MAX = 2**63 - 1
TASKS = ("p01-saturating-add", "p02-safe-midpoint", "p03-euclidean-division", "p04-checked-product")
NAMES = dict(zip(TASKS, ("saturating_add", "midpoint", "divide", "product")))


def oracle(task, a, b):
    if not (type(a) is int and type(b) is int and MIN <= a <= MAX and MIN <= b <= MAX):
        raise ValueError("outside I64 fixture domain")
    if task == TASKS[0]:
        return max(MIN, min(MAX, a + b))
    if task == TASKS[1]:
        if a > b:
            raise ValueError("midpoint requires ordered bounds")
        return (a + b) // 2
    if task == TASKS[2]:
        if b == 0:
            return "Zero"
        if a == MIN and b == -1:
            return "Overflow"
        remainder = a % abs(b)
        quotient = (a - remainder) // b
        return (quotient, remainder)
    if task == TASKS[3]:
        value = a * b
        return value if MIN <= value <= MAX else None
    raise ValueError("unsupported numeric task")


def cases(task, seed, public=False):
    if task not in TASKS:
        raise ValueError("unsupported numeric task")
    public_cases = {TASKS[0]: [(0, 0), (7, -2), (MAX, 1)],
                    TASKS[1]: [(0, 0), (1, 2), (-3, 0)],
                    TASKS[2]: [(7, 3), (-7, 3), (1, 0)],
                    TASKS[3]: [(2, 3), (0, 7), (MIN, -1)]}[task]
    if public:
        pairs = public_cases
    else:
        edges = [MIN, MIN + 1, -(2**40), -3, -2, -1, 0, 1, 2, 3, 2**40, MAX - 1, MAX]
        pairs = public_cases + [(a, b) for a in edges for b in edges]
        rng = random.Random(seed)
        pairs += [(rng.randint(MIN, MAX), rng.randint(MIN, MAX)) for _ in range(32)]
        if task == TASKS[1]:
            pairs = [(min(a, b), max(a, b)) for a, b in pairs]
        pairs = list(dict.fromkeys(pairs))
    return [(a, b, oracle(task, a, b)) for a, b in pairs]


L_MODEL = """module api.model;
pub record Division { quotient: I64, remainder: I64 }
pub enum DivisionError { Zero, Overflow }
"""
PY_MODEL = """from dataclasses import dataclass
from enum import Enum, auto
@dataclass(frozen=True)
class Division:
    quotient: int
    remainder: int
class DivisionError(Enum):
    Zero = auto()
    Overflow = auto()
"""
C_MODEL = """#pragma once
#include <cstdint>
#include <limits>
#include <optional>
#include <variant>
#include <stdexcept>
namespace api::model {
struct Division { std::int64_t quotient; std::int64_t remainder; };
enum class DivisionError { Zero, Overflow };
}
"""

L_BODIES = {
    TASKS[0]: """pub fn saturating_add(a: I64, b: I64) -> I64 {
    if b > 0 && a > MAX - b { return MAX; }
    if b < 0 && a < MIN - b { return MIN; }
    return a + b;
}""",
    TASKS[1]: """pub fn midpoint(a: I64, b: I64) -> I64 {
    var half: I64 = a / 2 + b / 2;
    let rest: I64 = a % 2 + b % 2;
    if rest == 2 { half = half + 1; }
    if rest < 0 { half = half - 1; }
    return half;
}""",
    TASKS[2]: """pub fn divide(a: I64, b: I64) -> Result<api.model.Division, api.model.DivisionError> {
    if b == 0 { return Err(api.model.DivisionError.Zero); }
    if a == MIN && b == -1 { return Err(api.model.DivisionError.Overflow); }
    var quotient: I64 = a / b;
    var remainder: I64 = a % b;
    if remainder < 0 {
        if b > 0 { quotient = quotient - 1; remainder = remainder + b; }
        else { quotient = quotient + 1; remainder = remainder - b; }
    }
    return Ok(api.model.Division { quotient: quotient, remainder: remainder });
}""",
    TASKS[3]: """pub fn product(a: I64, b: I64) -> Option<I64> {
    if a == 0 || b == 0 { return Some(0); }
    if a > 0 {
        if b > 0 { if a > MAX / b { return None; } }
        else { if b < MIN / a { return None; } }
    } else {
        if b > 0 { if a < MIN / b { return None; } }
        else { if a < MAX / b { return None; } }
    }
    return Some(a * b);
}""",
}
PY_BODIES = {
    TASKS[0]: """def saturating_add(a: int, b: int) -> int:
    total = a + b
    if total > MAX: return MAX
    if total < MIN: return MIN
    return total
""",
    TASKS[1]: """def midpoint(a: int, b: int) -> int:
    qa, ra = divmod(a, 2)
    qb, rb = divmod(b, 2)
    return qa + qb + (ra + rb) // 2
""",
    TASKS[2]: """def divide(a: int, b: int) -> Division | DivisionError:
    if b == 0: return DivisionError.Zero
    if a == MIN and b == -1: return DivisionError.Overflow
    q = abs(a) // abs(b)
    if (a < 0) != (b < 0): q = -q
    r = a - q * b
    if r < 0:
        if b > 0: q -= 1; r += b
        else: q += 1; r -= b
    return Division(q, r)
""",
    TASKS[3]: """def product(a: int, b: int) -> int | None:
    if a == 0 or b == 0: return 0
    value = a * b
    if value < MIN or value > MAX: return None
    return value
""",
}
C_BODIES = {
    TASKS[0]: """inline I64 saturating_add(I64 a, I64 b) {
    I64 out;
    if (__builtin_add_overflow(a, b, &out)) return b > 0 ? MAX : MIN;
    return out;
}""",
    TASKS[1]: """inline I64 midpoint(I64 a, I64 b) {
    I64 half = a / 2 + b / 2;
    I64 rest = a % 2 + b % 2;
    if (rest == 2) ++half;
    if (rest < 0) --half;
    return half;
}""",
    TASKS[2]: """inline std::variant<api::model::Division, api::model::DivisionError> divide(I64 a, I64 b) {
    using api::model::Division; using api::model::DivisionError;
    if (b == 0) return DivisionError::Zero;
    if (a == MIN && b == -1) return DivisionError::Overflow;
    I64 q = a / b; I64 r = a % b;
    if (r < 0) {
        if (b > 0) { --q; r += b; }
        else { ++q; r -= b; }
    }
    return Division{q, r};
}""",
    TASKS[3]: """inline std::optional<I64> product(I64 a, I64 b) {
    I64 out;
    if (__builtin_mul_overflow(a, b, &out)) return std::nullopt;
    return out;
}""",
}


def bodies(language, task, variant):
    canonical = {"l001": L_BODIES, "python": PY_BODIES, "cpp": C_BODIES}[language][task]
    if variant == "reference":
        return canonical
    if variant == "starter":
        if task in (TASKS[0], TASKS[2]):
            if language == "l001":
                signature = canonical.split(" {", 1)[0]
                return signature + (" { return 0; }" if task == TASKS[0] else " { return Err(api.model.DivisionError.Zero); }")
            if language == "python":
                return canonical.split("\n", 1)[0] + ("\n    return 0\n" if task == TASKS[0] else "\n    return DivisionError.Zero\n")
            signature = canonical.split(" {", 1)[0]
            return signature + (" { return 0; }" if task == TASKS[0] else " { return api::model::DivisionError::Zero; }")
        variant = "mutant"
    if variant != "mutant":
        raise ValueError("unknown source variant")
    if task == TASKS[0]:
        if language == "l001":
            return "pub fn saturating_add(a: I64, b: I64) -> I64 { let total: I64 = a + b; return total; }"
        if language == "python":
            return "def saturating_add(a: int, b: int) -> int:\n    return a + b\n"
        return "inline I64 saturating_add(I64 a, I64 b) { I64 out; if (__builtin_add_overflow(a,b,&out)) throw std::overflow_error(\"addition before saturation\"); return out; }"
    if task == TASKS[1]:
        if language == "l001":
            return "pub fn midpoint(a: I64, b: I64) -> I64 { return (a + b) / 2; }"
        if language == "python":
            return "def midpoint(a: int, b: int) -> int:\n    total = a + b\n    return total // 2 if total >= 0 else -((-total) // 2)\n"
        return "inline I64 midpoint(I64 a, I64 b) { I64 out; if (__builtin_add_overflow(a,b,&out)) throw std::overflow_error(\"midpoint intermediate\"); return out/2; }"
    if task == TASKS[2]:
        if language == "l001":
            return canonical.replace("if remainder < 0 {", "if false {")
        if language == "python":
            return canonical.replace("if r < 0:", "if False:")
        return canonical.replace("if (r < 0)", "if (false)")
    if language == "l001":
        return canonical.replace("if a == 0 || b == 0", "let premature: I64 = MAX / a;\n    if a == 0 || b == 0")
    if language == "python":
        return canonical.replace("    if a == 0", "    premature = MAX // a\n    if a == 0", 1)
    return canonical.replace("    I64 out;", "    if (a == 0) throw std::domain_error(\"division before zero check\");\n    I64 out;", 1)


def sources(language, task, variant="starter"):
    if task not in TASKS or language not in ("l001", "python", "cpp"):
        raise ValueError("unsupported numeric fixture")
    body = bodies(language, task, variant)
    name = NAMES[task]
    if language == "l001":
        header = "module api.arithmetic;\nimport api.model;\nconst MIN: I64 = -9223372036854775808;\nconst MAX: I64 = 9223372036854775807;\n"
        ret = {TASKS[2]: "Result<api.model.Division, api.model.DivisionError>", TASKS[3]: "Option<I64>"}.get(task, "I64")
        service = f"module api.service;\nimport api.model;\nimport api.arithmetic;\npub fn {name}(a: I64, b: I64) -> {ret} {{ return api.arithmetic.{name}(a, b); }}\n"
        values = {"src/api/model.l001": L_MODEL, "src/api/arithmetic.l001": header + body + "\n", "src/api/service.l001": service}
    elif language == "python":
        header = "from api.model import Division, DivisionError\nMIN = -(2**63)\nMAX = 2**63 - 1\n"
        ret = {TASKS[2]: "Division | DivisionError", TASKS[3]: "int | None"}.get(task, "int")
        service = f"from api.model import Division, DivisionError\nfrom api import arithmetic\ndef {name}(a: int, b: int) -> {ret}:\n    return arithmetic.{name}(a, b)\n"
        values = {"src/api/model.py": PY_MODEL, "src/api/arithmetic.py": header + body, "src/api/service.py": service}
    else:
        header = '#pragma once\n#include "model.hpp"\nnamespace api::arithmetic {\nusing I64 = std::int64_t;\ninline constexpr I64 MIN = std::numeric_limits<I64>::min();\ninline constexpr I64 MAX = std::numeric_limits<I64>::max();\n'
        ret = {TASKS[2]: "std::variant<api::model::Division, api::model::DivisionError>", TASKS[3]: "std::optional<std::int64_t>"}.get(task, "std::int64_t")
        service = f'#pragma once\n#include "arithmetic.hpp"\nnamespace api::service {{\ninline {ret} {name}(std::int64_t a, std::int64_t b) {{ return api::arithmetic::{name}(a,b); }}\n}}\n'
        values = {"src/api/model.hpp": C_MODEL, "src/api/arithmetic.hpp": header + body + "\n}\n", "src/api/service.hpp": service}
    comment = "#" if language == "python" else "//"
    notice = comment + " L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.\n"
    return {path: notice + text for path, text in values.items()}


def cpp_integer(value):
    return "(-9223372036854775807LL - 1LL)" if value == MIN else str(value) + "LL"


def driver(language, task, seed, public=False):
    data = cases(task, seed, public)
    name = NAMES[task]
    if language == "python":
        return ("import sys\nsys.path.insert(0, 'src')\nfrom api import service\nfrom api.model import Division, DivisionError\n"
                + "def require(value):\n    if not value: raise RuntimeError('numeric acceptance mismatch')\n"
                + "def run():\n"
                + "".join(f"    actual = service.{name}({a}, {b})\n    require(actual == "
                          + (f"Division({value[0]}, {value[1]})" if isinstance(value, tuple)
                             else "DivisionError." + value if isinstance(value, str) else repr(value)) + ")\n"
                          for a, b, value in data)
                + f"    print({len(data)})\n"
                + "try:\n    run()\nexcept Exception as error:\n    print(type(error).__name__, file=sys.stderr)\n    sys.exit(1)\n")
    if language == "cpp":
        lines = ['#include "api/service.hpp"', "#include <iostream>", "int main() { try {"]
        for index, (a, b, value) in enumerate(data):
            expr = f"api::service::{name}({cpp_integer(a)},{cpp_integer(b)})"
            if task in (TASKS[0], TASKS[1]):
                lines.append(f"if ({expr} != {cpp_integer(value)}) return 1;")
            elif task == TASKS[3]:
                lines.append(f"auto v{index} = {expr};")
                lines.append(f"if (v{index}.has_value()) return 1;" if value is None
                             else f"if (!v{index} || *v{index} != {cpp_integer(value)}) return 1;")
            else:
                lines.append(f"auto v{index} = {expr};")
                if isinstance(value, str):
                    lines.append(f"auto e{index} = std::get_if<api::model::DivisionError>(&v{index});")
                    lines.append(f"if (!e{index} || *e{index} != api::model::DivisionError::{value}) return 1;")
                else:
                    lines.append(f"auto d{index} = std::get_if<api::model::Division>(&v{index});")
                    lines.append(f"if (!d{index} || d{index}->quotient != {cpp_integer(value[0])} || d{index}->remainder != {cpp_integer(value[1])}) return 1;")
        lines.append(f'std::cout << "{len(data)}\\n"; return 0; }} catch (const std::exception&) {{ return 1; }} }}')
        return "\n".join(lines) + "\n"
    if language != "l001":
        raise ValueError("unsupported driver language")
    lines = ["module bench;", "import api.model;", "import api.service;"]
    for index, (a, b, value) in enumerate(data):
        # Small functions avoid quadratic CFG joins in a single giant acceptance body.
        lines.append(f"fn case{index}() -> I32 {{")
        expr = f"api.service.{name}({a}, {b})"
        if task in (TASKS[0], TASKS[1]):
            lines.append(f"if {expr} != {value} {{ return 1; }}")
        elif task == TASKS[3]:
            lines.append(f"let outcome{index}: Option<I64> = {expr};\nmatch outcome{index} {{")
            lines.append("Some(payload) => { return 1; },\nNone => {}," if value is None
                         else f"Some(payload) => {{ if payload != {value} {{ return 1; }} }},\nNone => {{ return 1; }},")
            lines.append("}")
        else:
            lines.append(f"let outcome{index}: Result<api.model.Division, api.model.DivisionError> = {expr};\nmatch outcome{index} {{")
            if isinstance(value, str):
                lines.append("Ok(payload) => { return 1; },\nErr(error) => { match error {")
                for variant in ("Zero", "Overflow"):
                    lines.append(f"api.model.DivisionError.{variant} => {{" + ("" if value == variant else " return 1; ") + "},")
                lines.append("} },")
            else:
                lines.append(f"Ok(payload) => {{ if payload.quotient != {value[0]} || payload.remainder != {value[1]} {{ return 1; }} }},\nErr(error) => {{ return 1; }},")
            lines.append("}")
        lines.append("return 0; }")
    lines.append("fn main() -> I32 !{io} {")
    lines.extend(f"if case{index}() != 0 {{ return 1; }}" for index in range(len(data)))
    lines.append(f"std.console.print_usize({len(data)}); return 0; }}")
    return "\n".join(lines) + "\n"
