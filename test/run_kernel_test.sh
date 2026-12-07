#!/usr/bin/env bash
# run_kernel_test.sh — compile and run the host-side regression test for the
# Ladder kernel (test/kernel_host_test.c). Needs only a C compiler + libm;
# no TI toolchain.
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"

# sh_params.h is generated into the stomphacks build dir by build.sh.
SH_PARAMS="$REPO/stomphacks/effects/ladder/build/sh_params.h"
if [ ! -f "$SH_PARAMS" ]; then
  echo "error: $SH_PARAMS not found — run ./build.sh once to generate it" >&2
  exit 1
fi

BIN="$(mktemp -d)/ktest"
gcc -O2 -Wall -I"$(dirname "$SH_PARAMS")" -o "$BIN" \
    "$REPO/test/kernel_host_test.c" "$REPO/effect/ladder.c" -lm
"$BIN"
