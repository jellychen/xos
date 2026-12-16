"""Stage distinct local media in a disposable directory without publishing source paths."""

import argparse
import csv
import hashlib
import os
from pathlib import Path
import shutil


FORMATS = {"image": "jpg jpeg png heic avif webp gif",
           "audio": "aif aiff caf wav m4a mp3 flac",
           "video": "mp4 mov m4v webm"}
TYPES = {ext: group for group, formats in FORMATS.items() for ext in formats.split()}


def digest(path):
    """Hash the complete real file outside any measured phase."""
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def collect(roots):
    """Ignore links, empty placeholders, generated build directories and duplicate bytes."""
    files = {}
    for root in roots:
        for folder, dirs, names in os.walk(root):
            dirs[:] = sorted(d for d in dirs if d not in {
                ".git", ".xmake", "build", "node_modules", "target", ".build", ".venv"})
            for name in sorted(names):
                path = Path(folder) / name
                ext = path.suffix.lower()[1:]
                if ext not in TYPES or path.is_symlink() or not path.is_file():
                    continue
                try:
                    if path.stat().st_size:
                        files.setdefault(digest(path), (path, ext))
                except PermissionError:
                    continue
    return files


def main():
    """Create stable ASCII file names, inventory and a byte-exact reference per media class."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("roots", type=Path, nargs="+")
    args = parser.parse_args()
    out = args.output.resolve()
    roots = [root.resolve(strict=True) for root in args.roots]
    if any(not root.is_dir() or out.is_relative_to(root) for root in roots):
        parser.error("Use input directories and a new, separate staging path")
    files = collect(roots)
    out.mkdir()
    with (out / "manifest.csv").open("x", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["kind", "name", "bytes", "sha256"])
        for group in FORMATS:
            folder = out / group
            folder.mkdir()
            count = total = 0
            for sha, (file, ext) in sorted(files.items()):
                if TYPES[ext] != group:
                    continue
                target = folder / f"m{count:06d}.{ext}"
                shutil.copyfile(file, target)
                if digest(target) != sha:
                    raise ValueError("Source changed during copy")
                size = target.stat().st_size
                writer.writerow([group, target.name, size, sha])
                count += 1
                total += size
            print(group, count, total, flush=True)


if __name__ == "__main__":
    main()
