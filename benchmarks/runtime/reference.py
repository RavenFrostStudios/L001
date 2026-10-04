#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Small deterministic reference calculations for runtime harness inputs."""

import hashlib
import json


LOW = -(1 << 63)
HIGH = (1 << 63) - 1
FAMILIES = {"checked_accumulation", "packed_traversal", "heapsort",
            "text_concat", "array_growth_clone", "file_processing"}


def checked(value):
    if not LOW <= value <= HIGH:
        raise ValueError("reference input overflows I64")
    return value


def canonical(value):
    return json.dumps(value, ensure_ascii=False, sort_keys=True,
                      separators=(",", ":")).encode("utf-8")


def checksum(value):
    return hashlib.sha256(canonical(value)).hexdigest()


def file_bytes(parameters):
    return b"".join(f"{((i * 53 + parameters['seed'] * 7) % 1000) - 500}\n".encode("ascii")
                    for i in range(parameters["lines"]))


def heapsort(values):
    # Independent reference algorithm, not a timed candidate implementation.
    n = len(values)

    def sift(root, end):
        while 2 * root + 1 < end:
            child = 2 * root + 1
            if child + 1 < end and values[child] < values[child + 1]:
                child += 1
            if values[root] >= values[child]:
                return
            values[root], values[child] = values[child], values[root]
            root = child

    for root in range(n // 2 - 1, -1, -1):
        sift(root, n)
    for end in range(n - 1, 0, -1):
        values[0], values[end] = values[end], values[0]
        sift(0, end)
    return values


def calculate(workload, parameters, contents=None):
    if workload == "checked_accumulation":
        total = 0
        for i in range(parameters["n"]):
            total = checked(total + ((i * 37 + parameters["seed"] * 11) % 101) - 50)
        return {"sum": total, "count": parameters["n"]}
    if workload == "packed_traversal":
        records = [[i * 7 - parameters["seed"], ((i + parameters["seed"]) % 7) - 3]
                   for i in range(parameters["count"])]
        for _ in range(parameters["passes"]):
            for pair in records:
                pair[0] = checked(pair[0] + pair[1])
        total = 0
        weighted = 0
        for index, pair in enumerate(records):
            total = checked(total + pair[0])
            weighted = checked(weighted + checked(pair[0] * (index + 1)))
        return {"sum": total, "weighted": weighted,
                "last": records[-1][0] if records else None}
    if workload == "heapsort":
        values = [((i * 73 + parameters["seed"] * 19) % 101) - 50
                  for i in range(parameters["n"])]
        return {"values": heapsort(values), "n": parameters["n"]}
    if workload == "text_concat":
        fragment = parameters["fragment"].encode("utf-8")
        value = b""
        for _ in range(parameters["count"]):
            value = value + fragment
        return {"byte_len": len(value), "bytes_hex": value.hex()}
    if workload == "array_growth_clone":
        values = []
        for i in range(parameters["n"]):
            values.append(((i * 29 + parameters["seed"] * 7) % 211) - 105)
        clone = values.copy()
        if values:
            values[0] = 999
        return {"original_sum": checked(sum(values)),
                "clone_sum": checked(sum(clone)), "clone_len": len(clone),
                "original_last": values[-1] if values else None}
    if workload == "file_processing":
        if contents is None:
            raise ValueError("file contents required")
        lines = contents.splitlines(keepends=True)
        if any(not line.endswith(b"\n") for line in lines):
            raise ValueError("file fixture must end each line with LF")
        numbers = [int(line[:-1].decode("ascii")) for line in lines]
        total = 0
        weighted = 0
        for index, value in enumerate(numbers):
            checked(value)
            total = checked(total + value)
            weighted = checked(weighted + checked(value * (index + 1)))
        return {"lines": len(numbers), "sum": total, "weighted": weighted}
    raise ValueError(f"unknown workload: {workload}")
