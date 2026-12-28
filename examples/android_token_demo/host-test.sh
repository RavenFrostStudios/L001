#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
set -euo pipefail

if [[ $# != 4 ]]; then
    echo 'usage: bash host-test.sh L001C TRANSFORMER WEIGHTS_JSON NEW_OUTPUT_DIRECTORY' >&2
    exit 2
fi
demo="$(cd "$(dirname "$0")" && pwd)"
out="$4"
bash "$demo/prepare-model.sh" "$1" "$3" "$out"
cc="${L001_TEST_CC:-gcc}"
link_flags=()
if [[ "${cc##*/}" == *clang* ]]; then link_flags+=(-fuse-ld=lld); fi
"$cc" "${link_flags[@]}" -std=c17 -O2 -shared -fPIC -pthread \
    -fno-fast-math -fno-unsafe-math-optimizations -ffp-contract=off \
    -I"$out/generated" "$demo/native/bridge.c" -lm -o "$out/bridge.so"
python3 "$demo/host-test.py" "$out/bridge.so" "$2" "$3" --report "$out/reference.json"
