#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Keep executable conformance sources aligned with the approved snippets."""

import pathlib
import re
import sys


root = pathlib.Path(sys.argv[1])
design = (root / "RFS_AI_Language_Codex_Astra_Design_v0_1.md").read_text()
fixtures = root / "tests/fixtures/conformance"
documentation = (root / "docs/conformance.md").read_text()
sections = {
    "scalar": "6.1 Complete scalar example",
    "record": "6.2 Records and updates",
    "array": "6.3 Arrays and explicit mutation",
    "error": "6.4 Recoverable errors",
    "enum": "6.5 Tagged enums and constants",
}

for name, heading in sections.items():
    match = re.search(
        rf"^### {re.escape(heading)}\n.*?^```l001\n(.*?)^```",
        design,
        re.M | re.S,
    )
    assert match, heading
    snippet = match.group(1).rstrip()
    fixture = (fixtures / f"{name}.l001").read_text().rstrip()
    if name in {"record", "enum"}:
        assert fixture.startswith("module app;\n\n"), name
        assert fixture.count(snippet) == 1, name
        assert fixture.index(snippet) > fixture.index("module app;"), name
    else:
        assert fixture == snippet, name
    assert f"{name}.l001" in documentation, name

for name in ("independent_numeric", "independent_aggregate", "negative_scalar",
             "negative_record", "negative_array", "negative_error", "negative_enum"):
    assert f"{name}.l001" in documentation, name
for command in ("bash tests/conformance.sh", "bash tests/all.sh",
                "--cc gcc", "--diagnostics json"):
    assert command in documentation, command

print(len(sections) + 11)
