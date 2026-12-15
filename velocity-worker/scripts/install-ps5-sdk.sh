#!/usr/bin/env bash
# Download and install the pinned public PS5 payload SDK outside this repo.
set -euo pipefail

PIN_VERSION="v0.50"
PIN_SHA256="2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2"
PIN_URL="https://github.com/ps5-payload-dev/sdk/releases/download/${PIN_VERSION}/ps5-payload-sdk.zip"

DEST="${PS5_PAYLOAD_SDK:-$HOME/ps5-payload-sdk}"
FORCE=0
if [[ "${1:-}" == "--force" ]]; then
  FORCE=1
fi

if [[ -x "$DEST/bin/prospero-clang" && "$FORCE" -eq 0 ]]; then
  echo "SDK already present at $DEST"
  echo "Set PS5_PAYLOAD_SDK=$DEST to use it."
  exit 0
fi

TMPDIR_SDK="$(mktemp -d "${TMPDIR:-/tmp}/ps5-sdk.XXXXXX")"
cleanup() { rm -rf "$TMPDIR_SDK"; }
trap cleanup EXIT

ZIP="$TMPDIR_SDK/ps5-payload-sdk.zip"
echo "Downloading ps5-payload-sdk ${PIN_VERSION}"
curl -fL --retry 3 -o "$ZIP" "$PIN_URL"

ACTUAL="$(shasum -a 256 "$ZIP" | awk '{print $1}')"
if [[ "$ACTUAL" != "$PIN_SHA256" ]]; then
  echo "checksum mismatch: expected $PIN_SHA256 got $ACTUAL" >&2
  exit 1
fi

UNPACK="$TMPDIR_SDK/unpack"
mkdir -p "$UNPACK"
unzip -q "$ZIP" -d "$UNPACK"

ROOT="$UNPACK"
if [[ ! -x "$ROOT/bin/prospero-clang" ]]; then
  NESTED="$(find "$UNPACK" -maxdepth 2 -type f -name prospero-clang | head -n 1 || true)"
  if [[ -z "$NESTED" ]]; then
    echo "unpacked SDK is missing bin/prospero-clang" >&2
    exit 1
  fi
  ROOT="$(cd "$(dirname "$NESTED")/.." && pwd)"
fi

mkdir -p "$(dirname "$DEST")"
if [[ "$FORCE" -eq 1 && -e "$DEST" ]]; then
  rm -rf "$DEST"
fi
mkdir -p "$DEST"
# Keep SDK files outside the Velocity tree.
cp -R "$ROOT"/. "$DEST"/
chmod +x "$DEST/bin/"* || true

if [[ ! -x "$DEST/bin/prospero-clang" ]]; then
  echo "install failed: $DEST/bin/prospero-clang is missing" >&2
  exit 1
fi

echo "Installed ps5-payload-sdk ${PIN_VERSION} to $DEST"
echo "export PS5_PAYLOAD_SDK=$DEST"
