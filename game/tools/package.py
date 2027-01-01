#!/usr/bin/env python3
"""Build a deterministic private source bundle. No installation or recovered files are read."""
import argparse
import gzip
import hashlib
import io
from pathlib import Path
import tarfile

from project_files import ROOT, project_files

PREFIX = "omsi-linux-source"


def bundle():
    files = {}
    for name, path in project_files(manual=True):
        data = path.read_bytes()
        if b"\x00" in data or b"\x7fELF" == data[:4] or data[:2] == b"MZ":
            raise ValueError(f"binary file refused: {name}")
        # The pinned SMAA shader has Latin-1 comments. Archive its original bytes.
        if name != "native/render/diligent/shaders/smaa/SMAA.hlsl":
            data.decode("utf-8")
        files[name] = (data, 0o755 if path.stat().st_mode & 0o111 else 0o644)
    lines = [f"{hashlib.sha256(data).hexdigest()}  {name}\n" for name, (data, _) in files.items()]
    files["SHA256SUMS"] = ("".join(lines).encode(), 0o644)
    out = io.BytesIO()
    with gzip.GzipFile(filename="", mode="wb", fileobj=out, mtime=0, compresslevel=9) as gz:
        with tarfile.open(fileobj=gz, mode="w", format=tarfile.PAX_FORMAT) as archive:
            for name, (data, mode) in files.items():
                info = tarfile.TarInfo(f"{PREFIX}/{name}")
                info.mode = mode
                info.size = len(data)
                info.mtime = 0
                archive.addfile(info, io.BytesIO(data))
    return out.getvalue(), len(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    outputs = parser.add_mutually_exclusive_group()
    outputs.add_argument("--output", type=Path, help="new .tar.gz output (default: content-named file in build/packages)")
    outputs.add_argument("--check", type=Path, help="verify a prior bundle against the current files")
    args = parser.parse_args()
    data, count = bundle()
    digest = hashlib.sha256(data).hexdigest()
    target = args.check or args.output or (ROOT/"build/packages"/f"{PREFIX}-{digest[:12]}.tar.gz")
    if args.check:
        if target.read_bytes() != data:
            raise SystemExit("Archive does not match the current source tree")
    else:
        if not target.name.endswith(".tar.gz"):
            parser.error("use a .tar.gz output name")
        if args.output is None:
            target.parent.mkdir(parents=True, exist_ok=True)
        if target.exists():
            if target.is_symlink() or not target.is_file() or target.read_bytes() != data:
                raise SystemExit(f"Refusing to replace {target}")
        else:
            with target.open("xb") as output:
                output.write(data)
    print(f"{count} source and documentation files plus SHA256SUMS, {len(data):,} bytes")
    print(f"{digest}  {target}")


if __name__ == "__main__":
    main()
