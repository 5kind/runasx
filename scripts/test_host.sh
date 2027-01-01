#!/usr/bin/env bash
# Host unit tests for pure parsing / identity / CLI / environment-plan logic
# and error-report formatting. Runs with the host compiler inside the builder
# image (not on device).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

CC="${CC:-cc}"
OUT="$ROOT/build/host-tests"
mkdir -p "$OUT"

COMMON_SRCS=(
    "$ROOT/src/util.c"
    "$ROOT/src/packages.c"
    "$ROOT/src/groups.c"
    "$ROOT/src/aid.c"
    "$ROOT/src/identity.c"
    "$ROOT/src/cli.c"
    "$ROOT/src/envplan.c"
)

"$CC" -std=c11 -O1 -g -Wall -Wextra -D_GNU_SOURCE \
    -I"$ROOT/src" \
    "${COMMON_SRCS[@]}" \
    "$ROOT/tests/test_unit.c" \
    -o "$OUT/test_unit"

# report.c includes <selinux/selinux.h>; on the host we link a tiny stub
# that provides getcon()/freecon() so the output formatting can be checked.
"$CC" -std=c11 -O1 -g -Wall -Wextra -D_GNU_SOURCE \
    -I"$ROOT/src" -I"$ROOT/tests/stub_selinux" \
    "$ROOT/src/report.c" \
    "$ROOT/tests/test_report.c" \
    -o "$OUT/test_report"

"$OUT/test_unit"
"$OUT/test_report"
