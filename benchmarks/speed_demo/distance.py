#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""One-row Levenshtein distance over the same deterministic sequences as L001."""

import sys


def distance(size: int) -> int:
    right = [(j * 53 + j // 11 + 7) % 251 for j in range(size)]
    row = list(range(size + 1))
    for i in range(1, size + 1):
        position = i - 1
        token = (position * 73 + position // 17 + 19) % 251
        diagonal = position
        row[0] = i
        for j in range(1, size + 1):
            above = row[j]
            left = row[j - 1]
            cost = 0 if token == right[j - 1] else 1
            best = diagonal + cost
            if above + 1 < best:
                best = above + 1
            if left + 1 < best:
                best = left + 1
            row[j] = best
            diagonal = above
    return row[size]


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: distance.py SIZE")
    size = int(sys.argv[1])
    if not 1 <= size <= 10000:
        raise SystemExit("SIZE must be between 1 and 10000")
    print(distance(size))
