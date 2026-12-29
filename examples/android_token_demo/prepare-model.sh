#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

if [[ $# != 3 ]]; then
    echo 'usage: bash prepare-model.sh L001C WEIGHTS_JSON NEW_OUTPUT_DIRECTORY' >&2
    exit 2
fi
demo="$(cd "$(dirname "$0")" && pwd)"
compiler="$(realpath "$1")"
weights="$(realpath "$2")"
out="$3"
[[ -x "$compiler" && -s "$weights" ]]
mkdir "$out"
mkdir -p "$out/model/src" "$out/assets" "$out/generated"
cp "$demo/model/main.l001" "$out/model/src/"
for module in ckpt layers tokenizer prediction; do
    cp "$demo/../tiny_transformer/src/$module.l001" "$out/model/src/"
done
cp "$demo/../tiny_transformer/l001.toml" "$out/model/l001.toml"
"$compiler" emit "$out/model" --kind c-lib > "$out/generated/model.c"
"$compiler" emit "$out/model" --kind c-header > "$out/generated/model.h"
cp "$weights" "$out/assets/weights.json"
(
    cd "$out/assets"
    sha256sum weights.json | cut -d' ' -f1 > weights.sha256
)
