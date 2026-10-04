# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.

"""Input-specialized native programs for the external measurement gate."""

def l001_source(case):
    p = case["input"]
    family = case["workload"]
    n = p.get("n", p.get("count", p.get("lines", 0)))
    seed = p.get("seed", 0)
    if family == "checked_accumulation":
        body = f"""
    var total: I64 = 0;
    for i in 0 .. {n} {{
        total = total + ((i * 37 + {seed} * 11) % 101) - 50;
    }}
    std.console.print_i64(total);
    std.console.print_usize({n});
"""
    elif family == "packed_traversal":
        body = f"""
    var values: Array<Pair> = [];
    for i in 0 .. {n} {{
        std.array.push(&mut values, Pair {{ position: i * 7 - {seed}, velocity: ((i + {seed}) % 7) - 3 }});
    }}
    for pass in 0 .. {p['passes']} {{
        for i in 0 .. std.array.len(&values) {{
            var pair: Pair = values[i];
            pair.position = pair.position + pair.velocity;
            values[i] = pair;
        }}
    }}
    var total: I64 = 0;
    var weighted: I64 = 0;
    for i in 0 .. std.array.len(&values) {{
        let pair: Pair = values[i];
        total = total + pair.position;
        weighted = weighted + pair.position * std.num.to_i64_or_trap(i + 1);
    }}
    std.console.print_i64(total);
    std.console.print_i64(weighted);
    std.console.print_i64(values[{n - 1}].position);
"""
    elif family == "heapsort":
        body = f"""
    var values: Array<I64> = [];
    for i in 0 .. {n} {{
        std.array.push(&mut values, ((i * 73 + {seed} * 19) % 101) - 50);
    }}
    std.array.sort(&mut values);
    std.console.print_usize(std.array.len(&values));
    for i in 0 .. std.array.len(&values) {{
        std.console.print_i64(values[i]);
    }}
"""
    elif family == "text_concat":
        fragment = p["fragment"].replace("\\", "\\\\").replace('"', '\\"').replace("\0", "\\0")
        body = f"""
    var value: Text = "";
    for i in 0 .. {p['count']} {{
        value = std.text.concat(&value, &"{fragment}");
    }}
    std.console.print_text(&value);
"""
    elif family == "array_growth_clone":
        body = f"""
    var values: Array<I64> = [];
    for i in 0 .. {n} {{
        std.array.push(&mut values, ((i * 29 + {seed} * 7) % 211) - 105);
    }}
    let copy: Array<I64> = std.array.clone(&values);
    if {n} > 0 {{ values[0] = 999; }}
    var original_sum: I64 = 0;
    var clone_sum: I64 = 0;
    for i in 0 .. std.array.len(&values) {{
        original_sum = original_sum + values[i];
        clone_sum = clone_sum + copy[i];
    }}
    std.console.print_i64(original_sum);
    std.console.print_i64(clone_sum);
    std.console.print_usize(std.array.len(&copy));
    std.console.print_i64(values[{n - 1}]);
"""
    elif family == "file_processing":
        body = """
    let argument = std.process.arg(0);
    match move argument {
        Some(path) => {
            let read_result = std.fs.read_bytes(&path);
            match move read_result {
                Ok(bytes) => {
                    var sign: I64 = 1;
                    var magnitude: I64 = 0;
                    var has_digit: Bool = false;
                    var lines: I64 = 0;
                    var total: I64 = 0;
                    var weighted: I64 = 0;
                    for i in 0 .. std.array.len(&bytes) {
                        let byte: U8 = bytes[i];
                        if byte == 45 && !has_digit && sign == 1 {
                            sign = -1;
                        } else if byte == 10 {
                            if !has_digit { return 2; }
                            let number: I64 = sign * magnitude;
                            lines = lines + 1;
                            total = total + number;
                            weighted = weighted + number * lines;
                            sign = 1;
                            magnitude = 0;
                            has_digit = false;
                        } else {
                            if byte < 48 || byte > 57 { return 3; }
                            magnitude = magnitude * 10 + std.num.to_i64_or_trap(byte) - 48;
                            has_digit = true;
                        }
                    }
                    if has_digit { return 4; }
                    std.console.print_i64(lines);
                    std.console.print_i64(total);
                    std.console.print_i64(weighted);
                    return 0;
                },
                Err(_) => { return 5; },
            }
        },
        None => { return 6; },
    }
"""
    else:
        raise ValueError(f"unknown native workload: {family}")
    record = "record Pair { position: I64, velocity: I64 }\n" if family == "packed_traversal" else ""
    ending = "" if family == "file_processing" else "    return 0;\n"
    return f"module benchmark_case;\n{record}fn main() -> I32 !{{io}} {{{body}{ending}}}\n"


CPP_HEADER = r"""#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

static int64_t checked(__int128 value) {
    if (value < std::numeric_limits<int64_t>::min() ||
        value > std::numeric_limits<int64_t>::max()) throw std::overflow_error("I64 overflow");
    return static_cast<int64_t>(value);
}
static int64_t add(int64_t a, int64_t b) { return checked((__int128)a + b); }
static int64_t mul(int64_t a, int64_t b) { return checked((__int128)a * b); }
static void line(int64_t value) { std::cout << value << '\n'; }
"""


def cpp_source(case):
    p = case["input"]
    family = case["workload"]
    n = p.get("n", p.get("count", p.get("lines", 0)))
    seed = p.get("seed", 0)
    if family == "checked_accumulation":
        body = f"""
    int64_t total = 0;
    for (int64_t i = 0; i < {n}; ++i)
        total = add(total, add(add(mul(i, 37), mul({seed}, 11)) % 101, -50));
    line(total); line({n});
"""
    elif family == "packed_traversal":
        body = f"""
    struct Pair {{ int64_t position, velocity; }};
    std::vector<Pair> values;
    for (int64_t i = 0; i < {n}; ++i)
        values.push_back({{add(mul(i, 7), -{seed}), add(add(i, {seed}) % 7, -3)}});
    for (int64_t pass = 0; pass < {p['passes']}; ++pass)
        for (size_t i = 0; i < values.size(); ++i) {{
            Pair pair = values[i];
            pair.position = add(pair.position, pair.velocity);
            values[i] = pair;
        }}
    int64_t total = 0, weighted = 0;
    for (size_t i = 0; i < values.size(); ++i) {{
        total = add(total, values[i].position);
        weighted = add(weighted, mul(values[i].position, checked((__int128)i + 1)));
    }}
    line(total); line(weighted); line(values.back().position);
"""
    elif family == "heapsort":
        body = f"""
    std::vector<int64_t> values;
    for (int64_t i = 0; i < {n}; ++i)
        values.push_back(add(add(mul(i, 73), mul({seed}, 19)) % 101, -50));
    std::make_heap(values.begin(), values.end());
    std::sort_heap(values.begin(), values.end());
    line(checked(values.size()));
    for (int64_t value : values) line(value);
"""
    elif family == "text_concat":
        data = p["fragment"].encode("utf-8")
        array = ", ".join(str(byte) for byte in data)
        body = f"""
    const unsigned char bytes[] = {{{array}}};
    const std::string fragment(reinterpret_cast<const char*>(bytes), sizeof(bytes));
    std::string value;
    for (int i = 0; i < {p['count']}; ++i) {{
        std::string next = value + fragment;
        value = std::move(next);
    }}
    std::cout.write(value.data(), static_cast<std::streamsize>(value.size()));
    std::cout.put('\\n');
"""
    elif family == "array_growth_clone":
        body = f"""
    std::vector<int64_t> values;
    for (int64_t i = 0; i < {n}; ++i)
        values.push_back(add(add(mul(i, 29), mul({seed}, 7)) % 211, -105));
    const std::vector<int64_t> clone = values;
    if (!values.empty()) values[0] = 999;
    int64_t original_sum = 0, clone_sum = 0;
    for (size_t i = 0; i < values.size(); ++i) {{
        original_sum = add(original_sum, values[i]);
        clone_sum = add(clone_sum, clone[i]);
    }}
    line(original_sum); line(clone_sum); line(checked(clone.size()));
    line(values.back());
"""
    elif family == "file_processing":
        body = r"""
    if (argc != 2) return 6;
    std::ifstream input(argv[1], std::ios::binary);
    if (!input) return 5;
    int64_t sign = 1, magnitude = 0, lines = 0, total = 0, weighted = 0;
    bool has_digit = false;
    char ch;
    while (input.get(ch)) {
        unsigned char byte = static_cast<unsigned char>(ch);
        if (byte == 45 && !has_digit && sign == 1) sign = -1;
        else if (byte == 10) {
            if (!has_digit) return 2;
            int64_t number = mul(sign, magnitude);
            lines = add(lines, 1);
            total = add(total, number);
            weighted = add(weighted, mul(number, lines));
            sign = 1; magnitude = 0; has_digit = false;
        } else {
            if (byte < 48 || byte > 57) return 3;
            magnitude = add(mul(magnitude, 10), byte - 48);
            has_digit = true;
        }
    }
    if (has_digit) return 4;
    line(lines); line(total); line(weighted);
"""
    else:
        raise ValueError(f"unknown native workload: {family}")
    return CPP_HEADER + "\nint main(int argc, char** argv) {\n" + body + "    return 0;\n}\n"
