#!/usr/bin/env python3
"""Embed SaveMgr dashboard files into a C source file."""
import pathlib
import sys

def emit_bytes(name, data: bytes) -> str:
    lines = [f"static const unsigned char {name}[] = {{"]
    row = []
    for i, b in enumerate(data):
        row.append(f"0x{b:02x}")
        if len(row) == 12:
            lines.append("    " + ", ".join(row) + ",")
            row = []
    if row:
        lines.append("    " + ", ".join(row))
    lines.append("};")
    lines.append(f"static const size_t {name}_len = {len(data)};")
    return "\n".join(lines) + "\n"

def main():
    if len(sys.argv) != 3:
        print("usage: embed-ui.py UI_DIR OUT_C", file=sys.stderr)
        return 2
    ui = pathlib.Path(sys.argv[1])
    out = pathlib.Path(sys.argv[2])
    files = [
        ("index.html", "index_html", "text/html; charset=utf-8"),
        ("styles.css", "styles_css", "text/css; charset=utf-8"),
        ("app.js", "app_js", "text/javascript; charset=utf-8"),
        ("tv.html", "tv_html", "text/html; charset=utf-8"),
        ("tv.css", "tv_css", "text/css; charset=utf-8"),
        ("tv.js", "tv_js", "text/javascript; charset=utf-8"),
    ]
    chunks = [
        '#include "velocity_savemgr/ui_embed.h"\n',
        "#include <string.h>\n\n",
    ]
    for rel, name, _ctype in files:
        chunks.append(emit_bytes(name, (ui / rel).read_bytes()))
        chunks.append("\n")
    chunks.append(
        """
int vsm_ui_embed_find(const char *rel, const char **data, size_t *len, const char **content_type) {
    if (!rel || !data || !len || !content_type) {
        return -1;
    }
"""
    )
    for rel, name, ctype in files:
        chunks.append(
            f'    if (strcmp(rel, "{rel}") == 0) {{\n'
            f"        *data = (const char *){name};\n"
            f"        *len = {name}_len;\n"
            f'        *content_type = "{ctype}";\n'
            "        return 0;\n"
            "    }\n"
        )
    chunks.append("    return -1;\n}\n")
    out.write_text("".join(chunks), encoding="utf-8")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
