#!/usr/bin/env bash
# build.sh — build the Ladder ZD2 effect (G3Xn + MS Plus variants).
#
# Prerequisites (see README "Toolchain"):
#   1. The stomphacks toolchain cloned to ./stomphacks (git clone
#      https://github.com/thammer/stomphacks stomphacks && cd stomphacks &&
#      python3 -m venv .venv && .venv/bin/pip install -r requirements.txt)
#   2. The TI C6000 compiler. On Linux, an i386 build works. Set ZOOM_TI_CGT
#      to its directory (it must contain bin/cl6x and include/).
#
# Usage:
#   ./build.sh            # build both G3Xn and MS Plus variants into files/
#   ZOOM_TI_CGT=/path/to/ti-cgt-c6000 ./build.sh
#
# The build writes the effect into stomphacks/effects/ladder/ (the kernel +
# manifests are copied there first), then copies the results into files/.

set -euo pipefail

REPO="$(cd "$(dirname "$0")" && pwd)"
SH="$REPO/stomphacks"
FX="$SH/effects/ladder"

if [ ! -d "$SH" ]; then
  echo "error: ./stomphacks not found. Clone it first (see README)." >&2
  exit 1
fi
if [ -z "${ZOOM_TI_CGT:-}" ]; then
  echo "error: ZOOM_TI_CGT is not set. Point it at the TI C6000 compiler dir." >&2
  exit 1
fi
if [ ! -x "$ZOOM_TI_CGT/bin/cl6x" ]; then
  echo "error: $ZOOM_TI_CGT/bin/cl6x not found (is ZOOM_TI_CGT correct?)" >&2
  exit 1
fi

# Copy the effect source into the toolchain's effects dir.
mkdir -p "$FX"
cp "$REPO/effect/ladder.c"              "$FX/ladder.c"
cp "$REPO/effect/manifest.g3xn.json"    "$FX/manifest.g3xn.json"
cp "$REPO/effect/manifest.msplus.json"  "$FX/manifest.json"

PY="$SH/.venv/bin/python3"
[ -x "$PY" ] || PY=python3

echo "=== building MS Plus variant (manifest.json) ==="
( cd "$SH" && ZOOM_TI_CGT="$ZOOM_TI_CGT" "$PY" tools/zd2_make_effect.py effects/ladder/manifest.json )
mkdir -p "$REPO/files/msplus"
cp "$FX/build/XXLAD2.ZD2" "$REPO/files/msplus/XXLAD2.ZD2"
cp "$FX/build/XXLAD2.ZIC" "$REPO/files/msplus/XXLAD2.ZIC"

echo "=== building G3Xn variant (manifest.g3xn.json) ==="
( cd "$SH" && ZOOM_TI_CGT="$ZOOM_TI_CGT" "$PY" tools/zd2_make_effect.py effects/ladder/manifest.g3xn.json )
cp "$FX/build/XXLAD2.ZD2" "$REPO/files/XXLAD2_g3xn_raw.ZD2"
mkdir -p "$REPO/files/g3xn"
# No .ZIC for the G3Xn target: stock G3Xn effects carry their icon in the
# ZD2's own ICON chunk (182-B 1-bpp BMP @128); 0/533 stock G3Xn .ZD2 have a
# companion .ZIC. The MS Plus build above keeps its .ZIC (that family needs it).

echo "=== converting G3Xn variant to stock G3Xn layout (target 0x07, PEDAL 0x0b, BMP icon, INFO, pedal flag) ==="
# --elf-pedal-flag: set bit 0x40 in the ELF .const row of the first parameter
# (Cutoff), matching stock PEDAL effects. Without it the expression pedal is
# not bound to Cutoff and the sweep does nothing.
python3 "$REPO/tools/to_g3xn_format.py" "$REPO/files/XXLAD2_g3xn_raw.ZD2" "$REPO/files/g3xn/XXLAD2.ZD2" --elf-pedal-flag --label LADR
rm -f "$REPO/files/XXLAD2_g3xn_raw.ZD2"

echo ""
echo "Done. Files in $REPO/files/ :"
ls -la "$REPO/files/"
echo ""
echo "NOTE: G3Xn target 0x07 + PEDAL group 0x0b and the stock layout (BMP icon, INFO,"
echo "header block) come from the 162 stock G3Xn effects and PDL_REV/PDL_BITC."
