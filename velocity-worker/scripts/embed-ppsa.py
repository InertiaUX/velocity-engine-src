#!/usr/bin/env python3
"""Write a C blob for the packaged PPSA11011 files. Does not copy SDK sources."""
import pathlib
import sys

def emit_array(name, data):
    lines = [f"static const unsigned char {name}[] = {{"]
    for i in range(0, len(data), 12):
        chunk = ", ".join(f"0x{b:02x}" for b in data[i:i + 12])
        lines.append(f"    {chunk},")
    lines.append("};")
    return "\n".join(lines)

def main():
    if len(sys.argv) != 3:
        print("usage: embed-ppsa.py PACKAGE_DIR OUT.c", file=sys.stderr)
        return 2
    package = pathlib.Path(sys.argv[1])
    out = pathlib.Path(sys.argv[2])
    files = {
        "eboot": package / "eboot.bin",
        "param": package / "sce_sys" / "param.json",
        "param_system": package / "sce_sys" / "param.json.system",
        "icon": package / "sce_sys" / "icon0.png",
    }
    blobs = {}
    for key, path in files.items():
        if not path.is_file() or path.stat().st_size == 0:
            print(f"missing package file: {path}", file=sys.stderr)
            return 1
        blobs[key] = path.read_bytes()
    parts = [
        "/* Generated from the packaged PPSA11011 files. Do not edit. */",
        '#include "ppsa_embed.h"',
        "",
        emit_array("k_eboot", blobs["eboot"]),
        emit_array("k_param", blobs["param"]),
        emit_array("k_param_system", blobs["param_system"]),
        emit_array("k_icon", blobs["icon"]),
        "",
        "int v_ppsa_embed_ready(void) { return 1; }",
        "const unsigned char *v_ppsa_embed_eboot(size_t *len) {",
        "    if (len) *len = sizeof(k_eboot);",
        "    return k_eboot;",
        "}",
        "const unsigned char *v_ppsa_embed_param(size_t *len) {",
        "    if (len) *len = sizeof(k_param);",
        "    return k_param;",
        "}",
        "const unsigned char *v_ppsa_embed_param_system(size_t *len) {",
        "    if (len) *len = sizeof(k_param_system);",
        "    return k_param_system;",
        "}",
        "const unsigned char *v_ppsa_embed_icon(size_t *len) {",
        "    if (len) *len = sizeof(k_icon);",
        "    return k_icon;",
        "}",
        "",
    ]
    out.write_text("\n".join(parts))
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
