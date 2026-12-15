#!/bin/sh
set -eu

ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
BUILD="$ROOT/build"
CACHE_BUILD="$HOME/Library/Caches/velocity-savemgr-build"
BIN="$BUILD/velocity-savemgr"

if [ ! -f "$BIN" ] && [ -f "$CACHE_BUILD/velocity-savemgr" ]; then
  BIN="$CACHE_BUILD/velocity-savemgr"
fi
if [ ! -f "$BIN" ]; then
  cmake -S "$ROOT" -B "$CACHE_BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Debug
  cmake --build "$CACHE_BUILD" -j4
  BIN="$CACHE_BUILD/velocity-savemgr"
fi

exec "$BIN" \
  --bind 127.0.0.1 \
  --port 8888 \
  --ui "$ROOT/ui"
