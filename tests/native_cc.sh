#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.

l001_native_cc() {
    local cc="${L001_TEST_CC:-gcc}"
    local flags=()
    if [[ "${cc##*/}" == *clang* ]]; then
        flags=(-fuse-ld=lld)
    fi
    "$cc" "${flags[@]}" "$@"
}
