#!/usr/bin/env bash
# Build the Velocity-owned PS5 payload ELF, home-screen package, and installer
# with the external SDK toolchain. The SDK stays outside this repository.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SDK="${PS5_PAYLOAD_SDK:-$HOME/ps5-payload-sdk}"
BUILD_DIR="${1:-$ROOT/build-ps5}"
TITLE_ID="PPSA11011"
HTTP_PORT="${VELOCITY_PS5_HTTP_PORT:-8888}"

if [[ ! -x "$SDK/bin/prospero-clang" ]]; then
  echo "PS5 payload SDK not found at $SDK" >&2
  echo "Run scripts/install-ps5-sdk.sh or set PS5_PAYLOAD_SDK." >&2
  exit 1
fi
if [[ ! -f "$SDK/toolchain/prospero.cmake" ]]; then
  echo "SDK CMake toolchain file is missing: $SDK/toolchain/prospero.cmake" >&2
  exit 1
fi
if [[ ! -f "$SDK/samples/install_app/make_fself.py" ]]; then
  echo "SDK fake SELF tool is missing: $SDK/samples/install_app/make_fself.py" >&2
  exit 1
fi

export PS5_PAYLOAD_SDK="$SDK"

configure_and_build() {
  local dir="$1"
  if command -v ninja >/dev/null 2>&1; then
    cmake -S "$ROOT" -B "$dir" -G Ninja \
      -DCMAKE_TOOLCHAIN_FILE="$SDK/toolchain/prospero.cmake" \
      -DVELOCITY_PS5_BUILD=ON \
      -DVELOCITY_PS5_HTTP_PORT="$HTTP_PORT" \
      -DCMAKE_BUILD_TYPE=Release
  else
    cmake -S "$ROOT" -B "$dir" \
      -DCMAKE_TOOLCHAIN_FILE="$SDK/toolchain/prospero.cmake" \
      -DVELOCITY_PS5_BUILD=ON \
      -DVELOCITY_PS5_HTTP_PORT="$HTTP_PORT" \
      -DCMAKE_BUILD_TYPE=Release
  fi
  cmake --build "$dir" -j4
}

# A previous embed may predate the system param blob. Drop it so the first
# link either uses the empty stub or a freshly generated embed.
drop_stale_embed() {
  local dir="$1"
  local embed="$dir/ppsa_embed.c"
  if [[ -f "$embed" ]] && ! grep -q 'v_ppsa_embed_param_system' "$embed"; then
    rm -f "$embed"
  fi
}

drop_stale_embed "$BUILD_DIR"
drop_stale_embed "${VELOCITY_PS5_BUILD_DIR:-$HOME/Library/Caches/velocity-ps5-build}"

ARTIFACT_DIR="$BUILD_DIR"
if ! configure_and_build "$BUILD_DIR"; then
  LOCAL_BUILD="${VELOCITY_PS5_BUILD_DIR:-$HOME/Library/Caches/velocity-ps5-build}"
  echo "payload rebuild retrying in a local CMake tree at $LOCAL_BUILD" >&2
  rm -rf "$LOCAL_BUILD" "$BUILD_DIR"
  configure_and_build "$LOCAL_BUILD"
  ARTIFACT_DIR="$LOCAL_BUILD"
  mkdir -p "$BUILD_DIR"
  cp "$ARTIFACT_DIR/velocity-engine.elf" \
     "$ARTIFACT_DIR/velocity-ppsa-eboot.elf" \
     "$ARTIFACT_DIR/velocity-ppsa-install.elf" \
     "$BUILD_DIR/"
  rm -rf "$BUILD_DIR/app"
  cp -R "$ARTIFACT_DIR/app" "$BUILD_DIR/app"
fi

ELF="$ARTIFACT_DIR/velocity-engine.elf"
APP_ELF="$ARTIFACT_DIR/velocity-ppsa-eboot.elf"
INSTALL_ELF="$ARTIFACT_DIR/velocity-ppsa-install.elf"
APP_DIR="$ARTIFACT_DIR/app/$TITLE_ID"
if [[ ! -f "$ELF" || ! -f "$APP_ELF" || ! -f "$INSTALL_ELF" || ! -f "$APP_DIR/eboot.bin" ]]; then
  echo "payload build finished without the expected artifacts" >&2
  exit 1
fi

if [[ "$ARTIFACT_DIR" != "$BUILD_DIR" ]]; then
  mkdir -p "$BUILD_DIR/app/$TITLE_ID"
  cp -R "$APP_DIR/." "$BUILD_DIR/app/$TITLE_ID/"
fi

# The first link embeds an empty title stub. Replace that stub, then relink
# the downloadable payload so the packaged eboot is the one that ships.
python3 "$ROOT/scripts/embed-ppsa.py" "$APP_DIR" "$ARTIFACT_DIR/ppsa_embed.c"
cmake --build "$ARTIFACT_DIR" --target velocity-worker-ps5 -j4
ELF="$ARTIFACT_DIR/velocity-engine.elf"
if [[ "$ARTIFACT_DIR" != "$BUILD_DIR" ]]; then
  cp "$ELF" "$BUILD_DIR/velocity-engine.elf"
fi

DIST_DIR="$(cd "$ROOT/.." && pwd)/dist"
mkdir -p "$DIST_DIR"
cp "$ELF" "$DIST_DIR/velocity-engine.elf"

file "$ELF"
file "$APP_ELF"
file "$INSTALL_ELF"
file "$BUILD_DIR/app/$TITLE_ID/eboot.bin"
file "$DIST_DIR/velocity-engine.elf"
echo "Payload ELF: $ELF"
echo "Download artifact: $DIST_DIR/velocity-engine.elf"
echo "Home-screen package: $BUILD_DIR/app/$TITLE_ID"
echo "Installer ELF: $INSTALL_ELF"
echo "Manager port in this build: $HTTP_PORT"
echo "Console load has not been verified by this build."
