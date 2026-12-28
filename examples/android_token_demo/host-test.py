# L001 - Created by RavenFrostStudios.
"""Compare the native bridge with the desktop CLI using one frozen checkpoint."""
import ctypes
from concurrent.futures import ThreadPoolExecutor
import argparse
import json
from pathlib import Path
import subprocess


class Reply(ctypes.Structure):
    _fields_ = [("status", ctypes.c_int), ("id", ctypes.c_ubyte), ("text", ctypes.c_char * 128)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", type=Path)
    parser.add_argument("transformer", type=Path)
    parser.add_argument("weights", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    bridge = ctypes.CDLL(str(args.library.resolve())).l001_demo_predict
    bridge.argtypes = (ctypes.c_char_p, ctypes.c_size_t) * 2
    bridge.restype = Reply
    weights = args.weights.resolve()
    cases = [
        ("  the  ", (0, 2, "cat")),
        ("the   cat   the", (0, 4, "mat")),
        ("the cat the mat and took", (0, 7, "nap")),
        ("", (1, 8, "empty_prompt")),
        ("   ", (1, 8, "empty_prompt")),
        ("the cat the mat and took nap", (1, 8, "prompt_too_long")),
        ("café", None),
        ("🦊", None),
        ("the cat the mat and took ", None),
    ]

    def predict(prompt, path=weights):
        path = str(path).encode()
        result = bridge(path, len(path), prompt, len(prompt))
        return result.status, result.id, result.text.decode()

    count = 0
    reference = []
    for prompt, expected in cases:
        desktop = subprocess.run(
            [str(args.transformer.resolve()), "generate", str(weights), prompt],
            capture_output=True, text=True, check=False, timeout=15,
        )
        if desktop.returncode == 0:
            fields = dict(line.split("=", 1) for line in desktop.stdout.splitlines())
            observed = 0, int(fields["NEXT_ID"]), fields["NEXT_TOKEN"]
        else:
            assert desktop.returncode == 1, desktop
            observed = 1, 8, desktop.stderr.strip()
        assert expected is None or observed == expected, (prompt, observed)
        assert predict(prompt.encode()) == observed, (prompt, observed)
        reference.append({"prompt": prompt, "status": observed[0], "id": observed[1], "text": observed[2]})
        count += 1

    for payload, error in [(b"the\0cat", "invalid_prompt_encoding"),
                           (b"\xff", "invalid_prompt_encoding"),
                           (b"x" * 4097, "input_too_large")]:
        assert predict(payload) == (1, 8, error)
        count += 1
    assert predict(b"the", weights.with_name("unavailable-checkpoint.json")) == (1, 8, "read_failed")
    count += 1
    calls = cases[:6] * 4
    with ThreadPoolExecutor(max_workers=4) as pool:
        for actual, (_, expected) in zip(pool.map(predict, (p.encode() for p, _ in calls)), calls, strict=True):
            assert actual == expected, actual
            count += 1
    if args.report:
        args.report.write_text(json.dumps(reference, indent=2, ensure_ascii=False) + "\n")
    print(f"BRIDGE_CASES={count}")


if __name__ == "__main__":
    main()
