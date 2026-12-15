#!/bin/sh
# Publish dist/velocity-engine.elf to the public GitHub releases repo.
# Usage: ./scripts/publish-engine-release.sh v0.4.0
set -eu

ROOT="$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)"
TAG="${1:-}"
REPO="${VELOCITY_ENGINE_RELEASES_REPO:-InertiaUX/velocity-engine}"
ELF="$ROOT/dist/velocity-engine.elf"

if [ -z "$TAG" ]; then
  echo "usage: $0 <tag>" >&2
  exit 2
fi

if [ ! -f "$ELF" ]; then
  echo "missing $ELF" >&2
  exit 1
fi

STAGE="$(mktemp -d "${TMPDIR:-/tmp}/velocity-engine-release.XXXXXX")"
trap 'rm -rf "$STAGE"' EXIT

cp "$ELF" "$STAGE/velocity-engine.elf"
( cd "$STAGE" && shasum -a 256 velocity-engine.elf > SHA256SUMS )
SUM="$(awk '{print $1}' "$STAGE/SHA256SUMS")"

gh release create "$TAG" \
  "$STAGE/velocity-engine.elf" \
  "$STAGE/SHA256SUMS" \
  -R "$REPO" \
  --title "velocity-engine $TAG" \
  --latest \
  --notes "velocity-engine.elf

SHA-256: $SUM

Send this file to the PS5. A payload loader must already be running. This is a build artifact. Console load is not hardware-verified until a real console run is recorded."

echo "published https://github.com/$REPO/releases/tag/$TAG"
