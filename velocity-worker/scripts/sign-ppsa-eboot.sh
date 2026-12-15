#!/usr/bin/env bash
# Fake-sign the freestanding home-screen ELF with the external SDK tool.
# The SDK tool stays outside this repository. Do not patch the ELF type
# unless that tool rejects the type this link produced.
set -euo pipefail

if [[ $# -ne 2 ]]; then
  echo "usage: sign-ppsa-eboot.sh EBOOT.ELF OUT.bin" >&2
  exit 2
fi

ELF="$1"
OUT="$2"
SDK="${PS5_PAYLOAD_SDK:-$HOME/ps5-payload-sdk}"
TOOL="$SDK/samples/install_app/make_fself.py"

if [[ ! -f "$ELF" ]]; then
  echo "home-screen ELF not found: $ELF" >&2
  exit 1
fi
if [[ ! -f "$TOOL" ]]; then
  echo "SDK fake SELF tool is missing: $TOOL" >&2
  exit 1
fi

# Public fake-sign blob length used by the external tool. Values match the
# recipe already used by this project's packaging script.
AUTHINFO="$(python3 - <<'PY'
print(" ".join([
    "00","00","00","00","00","00","00","00","00","00","00","00","00","1C","00","40","00","FF","00","00","00","00",
    "00","80","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","80",
    "00","40","00","40","00","00","00","00","00","00","00","80","00","00","00","00","00","00","00","08","00","40",
    "FF","FF","00","00","00","F0","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00",
    "00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00",
    "00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00","00",
    "00","00","00","00",
]))
PY
)"

sign() {
  python3 "$TOOL" \
    --ptype fake --paid 0x3800000000000022 \
    --auth-info "$AUTHINFO" \
    --app-version 0x07590001 \
    --fw-version 0x07590001 \
    "$1" "$OUT"
}

ETYPE="$(python3 - "$ELF" <<'PY'
import struct, sys
data = open(sys.argv[1], "rb").read(18)
print(struct.unpack_from("<H", data, 16)[0])
PY
)"

# make_fself accepts ET_EXEC and the SCE executable types.
if [[ "$ETYPE" -eq 2 || "$ETYPE" -eq 65024 || "$ETYPE" -eq 65040 || "$ETYPE" -eq 65048 ]]; then
  sign "$ELF"
  exit 0
fi

if [[ "$ETYPE" -eq 3 ]]; then
  PATCHED="${OUT}.sce.elf"
  python3 - "$ELF" "$PATCHED" <<'PY'
import shutil, struct, sys
src, dst = sys.argv[1], sys.argv[2]
shutil.copyfile(src, dst)
with open(dst, "r+b") as f:
    f.seek(16)
    f.write(struct.pack("<H", 0xFE18))
PY
  echo "home-screen ELF type was ET_DYN; patched a packaging copy so the fake SELF tool accepts it" >&2
  sign "$PATCHED"
  rm -f "$PATCHED"
  exit 0
fi

echo "home-screen ELF type $ETYPE is not accepted by the fake SELF tool" >&2
exit 1
