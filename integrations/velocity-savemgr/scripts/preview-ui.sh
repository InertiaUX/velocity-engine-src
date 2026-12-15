#!/bin/sh
set -eu

ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
CACHE_BUILD="${VELOCITY_SAVEMGR_BUILD_DIR:-$HOME/Library/Caches/velocity-savemgr-build}"
BIN="$CACHE_BUILD/velocity-savemgr"
JOBS="${VELOCITY_BUILD_JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || echo 4)}"

cmake -S "$ROOT" -B "$CACHE_BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build "$CACHE_BUILD" -j"$JOBS"

exec "$BIN" \
  --bind 127.0.0.1 \
  --port 8888 \
  --ui "$ROOT/ui"
