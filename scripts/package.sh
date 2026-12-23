#!/bin/sh
# Assembles dist/ (PortMaster layout): dist/pocketfedi.sh + dist/pocketfedi/
# Usage: scripts/package.sh <binary>
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=${1:-$ROOT/build-arm64/pocketfedi}
OUT=$ROOT/dist
rm -rf "$OUT"
mkdir -p "$OUT/pocketfedi"
cp "$ROOT/port/pocketfedi.sh" "$OUT/"
cp "$BIN" "$OUT/pocketfedi/pocketfedi"
cp "$ROOT/port/pocketfedi/README.txt" "$ROOT/config.example.ini" "$ROOT/assets/cacert.pem" "$OUT/pocketfedi/"
cp -r "$ROOT/assets/fonts" "$OUT/pocketfedi/fonts"
rm -f "$OUT"/pocketfedi/fonts/ui-*.otf # interface font for phones only
cp -r "$ROOT/fixtures" "$OUT/pocketfedi/fixtures"
cp "$ROOT/LICENSE" "$ROOT/NOTICE.md" "$OUT/pocketfedi/" 2>/dev/null || true
echo "Done: $OUT (copy pocketfedi.sh and pocketfedi/ into your ports folder)"
