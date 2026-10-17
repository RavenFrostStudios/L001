#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Isolated fail-closed aggregate receipt probes; no real milestone suite runs."""

import copy
import json
from pathlib import Path
import tempfile
from unittest.mock import patch

import local_suite as gate


CASES = 0


def check(condition, reason):
    global CASES
    if not condition:
        raise AssertionError(reason)
    CASES += 1


def rejects(action, reason):
    try:
        action()
    except (gate.Failure, OSError, ValueError):
        check(True, reason)
        return
    raise AssertionError(reason)


def aggregate(suites=("tests/a.sh", "tests/b.sh"), counts=(2, 3)):
    lines = ["L001_SUITE_BACKEND=gcc"]
    for name, count in zip(suites, counts):
        lines += [f"L001_CASES={count}",
                  f"L001_SUITE_DURATION suite={name} status=passed elapsed_ms=1 clock=fixture",
                  f"suite passed: {name} ({count} cases)"]
    lines += [f"L001_TOTAL_CASES={sum(counts)}"]
    return "\n".join(lines) + "\n"


def fixture(root, text=None, command=""):
    (root / "tests").mkdir(parents=True)
    (root / "compiler").mkdir()
    (root / "compiler/dummy.cpp").write_text("int fixture;\n", encoding="utf-8")
    for name in ("a", "b"):
        (root / f"tests/{name}.sh").write_text("#!/usr/bin/env bash\nexit 0\n", encoding="utf-8")
    text = aggregate() if text is None else text
    (root / "tests/all.sh").write_text(
        '#!/usr/bin/env bash\nset -euo pipefail\nrequired_suites=(tests/a.sh tests/b.sh)\n'
        'if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then\n'
        '[[ "${L001_TEST_CC:-}" == gcc && -z "${L001_TEST_COMPILER:-}" ]]\n'
        f"{command}\ncat <<'FIXTURE_OUTPUT'\n{text}FIXTURE_OUTPUT\nfi\n", encoding="utf-8")


def main():
    registry = ["tests/a.sh", "tests/b.sh"]
    text = aggregate()
    result = gate.parse_aggregate(text, registry)
    check(result["total_cases"] == 5 and result["suite_count"] == 2, "positive fixture counts")
    malformed = [
        text.replace("L001_SUITE_BACKEND=gcc", "L001_SUITE_BACKEND=clang"),
        text + "L001_SUITE_BACKEND=gcc\n",
        text.replace("L001_CASES=2", "L001_CASES=0"),
        text.replace("L001_CASES=2", "L001_CASES=-1"),
        text.replace("L001_CASES=2", "L001_CASES=2\nL001_CASES=2"),
        text.replace("L001_TOTAL_CASES=5", "L001_TOTAL_CASES=6"),
        text + "L001_TOTAL_CASES=5\n",
        text.replace("L001_TOTAL_CASES=5\n", ""),
        text.replace("suite passed: tests/a.sh (2 cases)", "suite passed: tests/a.sh (3 cases)"),
        text.replace("status=passed", "status=failed", 1),
        aggregate(tuple(reversed(registry))),
        aggregate((registry[0],), (2,)),
        aggregate((registry[0], registry[0]), (2, 3)),
        "L001_TOTAL_CASES=5\n" + text.replace("L001_TOTAL_CASES=5\n", ""),
        text.replace("L001_CASES=2\n", ""),
        text.replace("L001_SUITE_DURATION suite=tests/a.sh status=passed elapsed_ms=1 clock=fixture\n", ""),
    ]
    for index, output in enumerate(malformed):
        rejects(lambda output=output: gate.parse_aggregate(output, registry), f"malformed aggregate {index}")
    with tempfile.TemporaryDirectory(prefix="l001-local-suite-") as temporary:
        base = Path(temporary)
        root = base / "project"
        fixture(root)
        (root / "docs/evidence").mkdir(parents=True)
        (root / "docs/reference.md").write_text("normative fixture\n", encoding="utf-8")
        (root / "docs/evidence/output.json").write_text("{}\n", encoding="utf-8")
        (root / ".github/workflows").mkdir(parents=True)
        (root / ".github/workflows/ci.yml").write_text("name: fixture\n", encoding="utf-8")
        for name in gate.INPUT_FILES:
            (root / name).write_text("static fixture\n", encoding="utf-8")
        support = root / "build/history/report.json"
        support.parent.mkdir(parents=True)
        support.write_text('{"real":true}\n', encoding="utf-8")
        (root / "README.md").write_text("[historical report](build/history/report.json)\n", encoding="utf-8")
        (root / "examples/demo/build").mkdir(parents=True)
        (root / "examples/demo/build/generated.c").write_text("generated\n", encoding="utf-8")
        snapshot = gate.snapshot_inputs(root)
        check(not any("/build/" in name for name in snapshot), "generated build directories excluded")
        check(snapshot.get("build/history/report.json") == gate.sha_file(support),
              "actual linked build artifact included despite build exclusion")
        check("docs/reference.md" in snapshot and ".github/workflows/ci.yml" in snapshot and
              set(gate.INPUT_FILES).issubset(snapshot), "static docs, CI and root inputs included")
        check(not any(name.startswith("docs/evidence/") for name in snapshot),
              "mutable evidence output excluded")
        check(gate.load_registry(root) == registry, "source actual registry")
        with patch.object(gate.shutil, "which", return_value=None):
            rejects(lambda: gate.tool_versions(root), "missing tool cannot pass")
        output = base / "passed"
        receipt = gate.run(output, root, 5)
        check(receipt["status"] == "passed", "real Bash fixture succeeds")
        check(gate.validate_receipt(output / "receipt.json", root)["coverage"]["total_cases"] == 5,
              "independently validated raw logs")
        check(receipt["environment"]["variables"]["L001_TEST_CC"] == "gcc" and
              receipt["environment"]["compiler_override_removed"], "forced GCC and no compiler override")
        check(set(receipt["tools"]) == set(gate.TOOLS), "tool versions retained")
        check(receipt["inputs_before"] == receipt["inputs_after"], "complete input hashes retained")
        rejects(lambda: gate.run(output, root, 5), "existing receipt never overwritten")
        original = copy.deepcopy(receipt)
        for key, value in (("status", "unrun"), ("exit_status", 1), ("timed_out", True),
                           ("argv", ["bash", "tests/a.sh"]), ("cwd", "/wrong"),
                           ("timeout_seconds", 0), ("elapsed_ns", 0),
                           ("environment", {}), ("tools", {}), ("git_before", {}),
                           ("registry", ["tests/a.sh"]), ("inputs_after", {}), ("coverage", {})):
            altered = copy.deepcopy(original)
            altered[key] = value
            (output / "receipt.json").write_text(json.dumps(altered), encoding="utf-8")
            rejects(lambda: gate.validate_receipt(output / "receipt.json", root), f"fabricated {key} rejected")
        (output / "receipt.json").write_text(json.dumps(original), encoding="utf-8")
        stdout = (output / "stdout.log").read_bytes()
        (output / "stdout.log").write_bytes(stdout + b"fabrication\n")
        rejects(lambda: gate.validate_receipt(output / "receipt.json", root), "modified stdout rejected")
        (output / "stdout.log").write_bytes(stdout)
        (output / "stderr.log").unlink()
        rejects(lambda: gate.validate_receipt(output / "receipt.json", root), "absent raw artifact rejected")
        (output / "stderr.log").write_bytes(b"")
        for name in ("docs/reference.md", ".github/workflows/ci.yml", *gate.INPUT_FILES):
            content = (root / name).read_bytes()
            (root / name).write_bytes(content + b"changed\n")
            rejects(lambda: gate.validate_receipt(output / "receipt.json", root),
                    f"static input mutation rejected: {name}")
            (root / name).write_bytes(content)
        (root / "docs/evidence/output.json").write_text('{"new":true}\n', encoding="utf-8")
        check(gate.validate_receipt(output / "receipt.json", root)["status"] == "passed",
              "mutable evidence updates do not stale static-source receipt")
        support_bytes = support.read_bytes()
        support.write_bytes(b"modified retained report")
        rejects(lambda: gate.validate_receipt(output / "receipt.json", root),
                "changed linked build artifact invalidates receipt")
        support.unlink()
        rejects(lambda: gate.snapshot_inputs(root), "missing linked build artifact fails closed")
        support.write_bytes(support_bytes)
        original_readme = (root / "README.md").read_bytes()
        (root / "README.md").write_text("[unsafe](../outside.json)\n", encoding="utf-8")
        rejects(lambda: gate.snapshot_inputs(root), "unsafe documentation link fails closed")
        (root / "README.md").write_bytes(original_readme)
        (root / "compiler/dummy.cpp").write_text("changed\n", encoding="utf-8")
        rejects(lambda: gate.validate_receipt(output / "receipt.json", root), "stale source receipt rejected")
        (root / "compiler/dummy.cpp").write_text("int fixture;\n", encoding="utf-8")
        (root / "compiler/symlink").symlink_to(root / "tests", target_is_directory=True)
        rejects(lambda: gate.snapshot_inputs(root), "source directory symlink cannot evade hashes")
        (root / "compiler/symlink").unlink()
        (root / "tests/a.sh").unlink()
        rejects(lambda: gate.load_registry(root), "missing required suite rejected")
        check(gate.run(base / "missing", root, 5)["status"] == "failed", "missing suite cannot pass run")
        for label, command, wanted in (
            ("failed", "exit 9", False),
            ("mutation", "printf changed >> compiler/dummy.cpp", False),
            ("timeout", "sleep 5", True),
        ):
            project = base / label
            fixture(project, command=command)
            failed = gate.run(base / f"{label}-evidence", project, 1 if wanted else 5)
            check(failed["status"] == "failed", f"{label} command fails receipt")
            if wanted:
                check(failed["timed_out"] and failed["exit_status"] != 0, "timeout kills process group")
        partial = base / "partial-project"
        fixture(partial, text=aggregate((registry[0],), (2,)))
        check(gate.run(base / "partial-evidence", partial, 5)["status"] == "failed",
              "zero-exit partial aggregate cannot pass")
    print(f"L001_CASES={CASES}")


if __name__ == "__main__":
    main()
