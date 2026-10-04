#!/usr/bin/env bash
set -euo pipefail

for argument in "$@"; do
    if [[ "$argument" == '-std=c17' ]]; then
        printf 'compile\n' >>"$L001_WRAPPER_LOG"
        break
    fi
done
exec gcc "$@"
