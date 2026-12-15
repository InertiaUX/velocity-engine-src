#!/usr/bin/env python3
"""List C sources without glob character classes. Paths may contain brackets."""

import os
import sys


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: list-c-sources.py <src-dir> <out-list>", file=sys.stderr)
        return 2
    root = os.path.abspath(sys.argv[1])
    out_path = os.path.abspath(sys.argv[2])
    paths = []
    if not os.path.isdir(root):
        print(f"source directory is missing: {root}", file=sys.stderr)
        return 1
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [name for name in sorted(dirnames) if not name.startswith(".")]
        for name in sorted(filenames):
            if name.startswith(".") or not name.endswith(".c"):
                continue
            paths.append(os.path.join(dirpath, name))
    if not paths:
        print(f"no C sources in {root}", file=sys.stderr)
        return 1
    out_dir = os.path.dirname(out_path)
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as handle:
        handle.write("\n".join(paths) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
