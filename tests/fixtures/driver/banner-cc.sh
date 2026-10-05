#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
if [[ "${1:-}" == --version ]]; then
    exec "${L001_REAL_TEST_CC:?}" "$@"
fi
printf 'L001 fixture backend build log\n'
flags=()
[[ "${L001_REAL_TEST_CC##*/}" == *clang* ]] && flags+=(-fuse-ld=lld)
exec "$L001_REAL_TEST_CC" "${flags[@]}" "$@"
