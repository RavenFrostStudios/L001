#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Check local reference coverage, links, and example registration."""

import collections
import json
import pathlib
import re
import sys
from urllib.parse import unquote


root = pathlib.Path(sys.argv[1]).resolve()
report = json.loads(pathlib.Path(sys.argv[2]).read_text())
feature_map = json.loads((root / "docs/feature-map.json").read_text())
reference = (root / "docs/reference.md").read_text()
grammar = (root / "docs/grammar.ebnf").read_text()
registry = (root / "tests/all.sh").read_text()
count = 0

assert feature_map["version"] == 1
assert feature_map["reference"] == "docs/reference.md"
assert feature_map["unsupported"] == report["unsupported"]
assert feature_map["experimental"] == report["experimental"]
count += 3

headings = {
    re.sub(r"[^a-z0-9 -]", "", title.lower()).replace(" ", "-")
    for title in re.findall(r"^## (.+)$", reference, re.M)
}
required_sections = {
    "grammar-and-source", "types-and-numeric-semantics",
    "evaluation-ownership-and-effects", "owned-data-and-standard-library",
    "failures-and-diagnostics", "toolchain-and-agent-tools",
    "complexity-and-cost", "verification-extension-and-limits",
}
assert required_sections <= headings
count += len(required_sections)

registered = set(re.findall(r"^\s+(tests/[a-z0-9_]+\.sh)$", registry, re.M))
groups = feature_map["groups"]
assert len({group["name"] for group in groups}) == len(groups)
all_features = []
examples = []
for group in groups:
    assert group["section"] in headings, group["name"]
    assert group["suite"] in registered, group["name"]
    path = root / group["example"]
    assert path.exists(), path
    assert path.is_dir() or path.suffix == ".l001"
    assert group["implemented"], group["name"]
    all_features.extend(group["implemented"])
    examples.append(group["example"])
    count += 1
assert not [name for name, n in collections.Counter(all_features).items() if n != 1]
assert set(all_features) == set(report["implemented"])
assert len(all_features) == len(report["implemented"])
assert not (set(all_features) & set(report["unsupported"]))
count += 4

productions = re.findall(r"^([a-z_]+)\s*=", grammar, re.M)
assert len(productions) == len(set(productions))
assert {
    "file", "module_decl", "import_decl", "qualified_name", "declaration",
    "function", "extern_function", "type", "effects", "record",
    "enumeration", "constant", "block", "statement", "binding",
    "assignment", "return_stmt", "if_stmt", "while_stmt", "for_stmt",
    "match_stmt", "match_arm", "pattern", "variant_pattern", "expression",
    "logic_or", "logic_and", "equality", "relation", "shift", "additive",
    "multiplicative", "unary", "postfix", "primary", "integer", "float",
    "text", "escape", "identifier",
} <= set(productions)
assert "comparison chains" in grammar.lower() and "L001-SYN-005" in grammar
count += 3

public_markers = [
    "fn f(", "let x", "var y", "return x", "while cond", "for i in",
    "break;", "continue;", "match value", "const LIMIT", "record Pair",
    "enum Choice", "Option<T>", "Result<T,E>", "match move", "result?",
    "Array<T>", "&mut T", "move x", "!{io, ffi}", "panic(\"message\")",
    "std.num.wrapping_add", "parse_SUFFIX", "format_SUFFIX",
    "std.num.to_i32", "std.array.len", "std.array.sort",
    "std.text.byte_len", "std.text.from_utf8", "std.console.print_i64",
    "std.process.arg_count", "std.fs.read_bytes", "write_text",
    "std.discard_result", "extern \"C\"", "--diagnostics text|json",
    "capabilities --json", "test", "verify", "eval",
]
for marker in public_markers:
    assert marker in reference, f"missing public construct/rule: {marker}"
    count += 1
for word in ("requires", "ensures", "invariant", "old", "result", "test",
             "property", "comptime", "verify"):
    assert word in grammar and word in reference
    count += 1
assert "no solver" in reference.lower() and "not_requested" in reference
assert "Clang/LLD parity" in reference and "not" in reference
count += 2

markdown = [root / "README.md"]
markdown += sorted((root / "docs").glob("*.md"))
markdown += sorted((root / "docs/decisions").glob("*.md"))
link_pattern = re.compile(r"(?<!!)\[[^\]]+\]\(([^)]+)\)")
for document in markdown:
    for target in link_pattern.findall(document.read_text()):
        if target.startswith(("http://", "https://", "mailto:")):
            continue
        local, _, fragment = unquote(target).partition("#")
        destination = (document.parent / local).resolve() if local else document
        assert destination.is_relative_to(root), (document, target)
        assert destination.exists(), (document, target)
        if document == root / "docs/reference.md":
            if destination.suffix == ".l001":
                examples.append(str(destination.relative_to(root)))
            elif destination.is_dir() and (destination / "l001.toml").is_file():
                examples.append(str(destination.relative_to(root)))
        if fragment and destination.suffix == ".md":
            text = destination.read_text()
            anchors = {
                re.sub(r"[^a-z0-9 -]", "", title.lower()).replace(" ", "-")
                for title in re.findall(r"^#{1,6} (.+)$", text, re.M)
            }
            assert fragment in anchors, (document, target)
        count += 1

print(count)
for example in sorted(set(examples)):
    print(example)
