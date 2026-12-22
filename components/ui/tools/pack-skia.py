"""Pack the exact object union of a Windows Skia GN build. Requires the intact obj directory."""
import argparse
from collections import Counter
from hashlib import sha256
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import shutil
import zipfile


def members(path):
    """Read COFF archive payload hashes, excluding linker indexes and the long-name table."""
    with path.open("rb") as stream:
        if stream.read(8) != b"!<arch>\n":
            raise ValueError(f"Expected an ordinary COFF archive: {path}")
        while header := stream.read(60):
            if len(header) != 60 or header[-2:] != b"`\n":
                raise ValueError(f"Invalid member in {path}")
            size = int(header[48:58])
            body = stream.read(size)
            if len(body) != size:
                raise ValueError(f"Truncated member in {path}")
            if size % 2:
                stream.read(1)
            if header[:16].strip() not in (b"/", b"//"):
                yield sha256(body).digest()


def pack(root, libraries, output, lib):
    root = root.resolve()
    output = output.resolve()
    if output.exists() or output.suffix.lower() != ".lib":
        raise ValueError("Choose a new .lib file. Input archives must remain available.")
    objects = {}
    expected = set()
    total = 0
    for name in libraries:
        archive = (root / name).resolve()
        if archive.parent != root or archive.suffix.lower() != ".lib":
            raise ValueError(f"Expected a library in {root}")
        total += archive.stat().st_size
        listed = subprocess.check_output([lib, "/nologo", "/list", archive.name], cwd=root, text=True)
        hashes = Counter()
        for line in listed.splitlines():
            path = (root / line.strip()).resolve()
            if not path.is_relative_to(root / "obj") or path.suffix.lower() != ".obj":
                raise ValueError(f"Expected a local GN object, got {line}")
            if path not in objects:
                objects[path] = sha256(path.read_bytes()).digest()
            hashes[objects[path]] += 1
        if not hashes or hashes != Counter(members(archive)):
            raise ValueError(f"Objects differ from {name}. Finish the GN build first.")
        expected.update(hashes)
    # Remove repeated paths only. Never guess which objects a future application needs.
    with TemporaryDirectory(dir=root) as scratch:
        rsp = Path(scratch) / "objects.rsp"
        rsp.write_text("".join(f'"{p.relative_to(root)}"\n' for p in objects), encoding="ascii")
        result = Path(scratch) / "merged.lib"
        subprocess.run([lib, "/nologo", "/out:" + str(result.relative_to(root)),
                        "@" + str(rsp.relative_to(root))], cwd=root, check=True)
        if Counter(members(result)) != Counter(objects.values()) or set(objects.values()) != expected:
            raise ValueError("Merged library failed object verification")
        with output.open("xb") as dest:
            dest.write(result.read_bytes())
    print(f"{len(objects)} verified objects, {total} input bytes, {output.stat().st_size} packed bytes")


def distribute(library, destination):
    """Compress for transport only. Check the complete extracted archive before publishing."""
    if destination.suffix.lower() != ".zip" or destination.exists():
        raise ValueError("Choose a new .zip file")
    with TemporaryDirectory(dir=destination.parent) as scratch:
        packed = Path(scratch) / "library.zip"
        with zipfile.ZipFile(packed, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
            archive.write(library, library.name)
        with zipfile.ZipFile(packed) as archive, archive.open(library.name) as decoded, library.open("rb") as src:
            while chunk := src.read(1024 * 1024):
                if decoded.read(len(chunk)) != chunk:
                    raise ValueError("Archive verification failed")
            if decoded.read(1):
                raise ValueError("Unexpected trailing data")
        with packed.open("rb") as src, destination.open("xb") as dest:
            shutil.copyfileobj(src, dest)
    print(f"Verified transport ZIP: {destination.stat().st_size} bytes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("libraries", nargs="+")
    parser.add_argument("--lib", default="lib.exe", help="MSVC librarian executable")
    parser.add_argument("--zip", type=Path, help="Optional verified archive of the merged library")
    args = parser.parse_args()
    if args.zip and (args.zip.exists() or args.zip.suffix.lower() != ".zip" or not args.zip.parent.is_dir()):
        parser.error("Choose a new .zip path in an existing directory")
    pack(args.root, args.libraries, args.output, args.lib)
    if args.zip:
        distribute(args.output, args.zip)
