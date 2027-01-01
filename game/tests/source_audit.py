#!/usr/bin/env python3
"""Record or compare file metadata for the original installation during a local play test."""

import argparse
import hashlib
import json
import os
from pathlib import Path


def inventory(root):
    root = root.resolve(strict=True)
    critical = {"logfile.txt", "options.cfg", "Omsi.exe"}
    result = {}
    for directory, folders, files in os.walk(root, onerror=fail):
        parent = Path(directory)
        for name in files + folders:
            item = parent / name
            info = item.lstat()
            rel = item.relative_to(root).as_posix()
            row = [info.st_ino, info.st_size, info.st_mode, info.st_mtime_ns, info.st_ctime_ns]
            if (rel in critical or rel.lower().endswith((".osn", ".owt"))) and not item.is_symlink() and item.is_file():
                row.append(hashlib.sha256(item.read_bytes()).hexdigest())
            result[rel] = row
    return result


def fail(error):
    raise error


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("record", "compare"))
    parser.add_argument("game", type=Path)
    parser.add_argument("manifest", type=Path)
    args = parser.parse_args()
    if args.manifest.resolve().is_relative_to(args.game.resolve()):
        parser.error("Keep the audit file outside the original installation.")
    current = inventory(args.game)
    if args.action == "record":
        with args.manifest.open("x") as f:
            json.dump(current, f, separators=(",", ":"))
        print(f"Recorded {len(current)} files and directories")
    else:
        old = json.loads(args.manifest.read_text())
        changes = [name for name in current.keys() | old.keys() if current.get(name) != old.get(name)]
        if changes:
            for name in sorted(changes)[:20]:
                print(name)
            raise SystemExit(f"{len(changes)} entries changed in the original installation")
        print(f"Verified {len(current)} unchanged files and directories, including "
              f"{sum(len(v) == 6 for v in current.values())} content hashes")
