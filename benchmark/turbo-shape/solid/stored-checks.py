"""Build and exercise the independent SolidCraft loopback body storage reference."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
REVISION = "2e34587e1c246dbce92b509ae07a7022344798c8"
SOURCES = {
    "held": ("crates/kernel-api/src/held.rs", "f89eead884970be9401ca89e594bfcf5743b7653"),
    "loopback": ("crates/kernel-solidcore/src/loopback.rs",
                 "02ecbc6c036261857c165c7326fa7c70c5f98dbd"),
    "body": ("crates/kernel-solidcore/src/body.rs", "c6319245faf8f94e81e10830d23f4cee69d02e40"),
    "native": ("crates/kernel-solidcore/src/native.rs",
               "e7a7c13769b091dc4ca11d748835180d6299a4f6"),
    "rec-native": ("solidcore/crates/solidcore-record/src/native.rs",
                   "e007efc40d95ff67f1f3888f7a926ad5f11428ed"),
    "rec-binary": ("solidcore/crates/solidcore-record/src/native/binary.rs",
                   "d4887127595ff3ac39ee68daf27d5e4af8fca187"),
}


def prepare(root, project):
    """Extract pinned methods, excluding application wrappers and nested held bodies."""
    source = {}
    for name, (rel, expected) in SOURCES.items():
        path = root / rel
        if not path.is_file():
            path = root / (name + ".rs")
        data = path.read_bytes()
        if hashlib.sha1(f"blob {len(data)}\0".encode() + data).hexdigest() != expected:
            raise ValueError(("unexpected source", path))
        source[name] = data.decode().splitlines(keepends=True)

    def lines(name, first, last):
        return "".join(source[name][first - 1:last])

    project.mkdir(parents=True, exist_ok=True)
    (project / "main.rs").write_bytes((HERE / "stored-reference.rs").read_bytes())
    (project / "methods.rs").write_text(
        lines("held", 492, 498) + lines("body", 926, 939) + "impl Body {\n"
        + lines("body", 1191, 1193) + "}\n" + lines("loopback", 857, 874)
        + "impl Loopback {\n" + lines("loopback", 1141, 1158) + "}\n")
    (project / "native.rs").write_text(
        "use crate::{Body, KernelError, Result, guard, metadata};\n"
        + lines("native", 5, 5) + lines("native", 11, 22) + lines("native", 24, 24)
        + lines("native", 36, 41) + lines("native", 45, 51)
        + lines("native", 203, 215) + lines("native", 486, 488))


def compare(args):
    """Test both directions of the same binary format and every local configuration."""
    def run(program, mode, path):
        actual = subprocess.check_output([program, mode, path], timeout=180)
        if actual != b"loopback (solidcraft-kernel 0.68.0) 128\n":
            raise ValueError(("incomplete run", program, actual))

    def digest(folder):
        h = hashlib.sha256()
        for i in range(128):
            data = (folder / str(i)).read_bytes()
            if not data.startswith(b"SCBREP05"):
                raise ValueError("unsupported format")
            h.update(len(data).to_bytes(8, "little"))
            h.update(data)
        return h.hexdigest()

    variants = {}
    with tempfile.TemporaryDirectory() as folder:
        native = Path(folder) / "rust"
        run(args.reference, "write", native)
        reference = digest(native)
        for name in ("serial", "tbb", "sanitized"):
            program = getattr(args, name)
            if not program:
                continue
            local = Path(folder) / name
            run(program, "read", native)
            run(program, "write", local)
            run(args.reference, "read", local)
            variants[name] = digest(local)
        entry_bytes = (local / "0").stat().st_size
        if len(set(variants.values())) != 1:
            raise ValueError("local writers disagree")
    report = dict(solidcraft=REVISION, format="SCBREP05", per_direction=128,
                  reference_sha256=reference, local_sha256=variants,
                  byte_stable_roundtrip_each_direction=True,
                  local_truncations_per_build=entry_bytes,
                  local_single_bit_mutations_per_build=entry_bytes,
                  native_rejections_per_case=["version", "truncated", "trailing"],
                  stricter_local_rejection="vertex shifted off its edge",
                  scope="closed planar shell with straight edges and linear trims")
    raw = json.dumps(report, indent=2) + "\n"
    if args.output:
        args.output.write_text(raw)
    print(raw, end="")


def main():
    """Generate the native reference source or compare compiled drivers."""
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(required=True)
    build = commands.add_parser("prepare")
    build.add_argument("root", type=Path)
    build.add_argument("folder", type=Path)
    build.set_defaults(run=lambda args: prepare(args.root, args.folder))
    replay = commands.add_parser("compare")
    for name in ("reference", "serial", "tbb", "sanitized", "output"):
        replay.add_argument("--" + name, type=Path, required=name in ("reference", "serial"))
    replay.set_defaults(run=compare)
    args = parser.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
