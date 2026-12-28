"""Prepare a pinned SolidCraft Backend replay and compare native box exchanges."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess


REVISION = "2e34587e1c246dbce92b509ae07a7022344798c8"
HERE = Path(__file__).resolve().parent
SOURCES = {
    "backend": ("crates/kernel-api/src/lib.rs", "2ce2d2f528880c841a79085ddcf67e1b2ac7a672"),
    "backend-mod": ("crates/kernel-solidcore/src/backend/mod.rs",
                    "aa57a427054e449d82ed02943ec75eed8d2aa8d4"),
    "body": ("crates/kernel-solidcore/src/body.rs", "c6319245faf8f94e81e10830d23f4cee69d02e40"),
    "exact-kernel-api": ("crates/kernel-api/src/exact.rs",
                         "fbfb8638103cfd4d1c52df779113b183069d6a5a"),
    "exact-kernel-solidcore": ("crates/kernel-solidcore/src/exact.rs",
                               "49c1a9e7fb0aa320a7aec6d10179652846da04ae"),
}


def prepare(root, folder):
    """Keep original record checking, exact assembly, and the seven adapter methods."""
    folder.mkdir(parents=True, exist_ok=True)
    files = {}
    for name, (path, digest) in SOURCES.items():
        source = root / path
        if not source.is_file():
            source = root / (name + ".rs")
        data = source.read_bytes()
        if hashlib.sha1(f"blob {len(data)}\0".encode() + data).hexdigest() != digest:
            raise ValueError(("source mismatch", source))
        files[name] = data.decode().splitlines(keepends=True)

    def code(name, first, last):
        return "".join(files[name][first - 1:last])

    api = (code("backend", 167, 173) + code("backend", 179, 353) + "}\n"
           + code("backend", 368, 386) + code("backend", 454, 457) + "type Error;\n"
           + code("backend", 459, 489) + code("exact-kernel-api", 21, 165))
    api = "".join(line for line in api.splitlines(keepends=True)
                  if not line.strip().startswith("#[serde"))
    (folder / "api.rs").write_text(api.replace(", Serialize, Deserialize", ""))
    (folder / "adapter.rs").write_text(code("body", 926, 939) + code("body", 959, 969)
                                       + code("backend-mod", 54, 92))
    # All fixture faces supply their pcurves. No optional trim fitting or history is needed.
    exact = "exact-kernel-solidcore"
    (folder / "exact.rs").write_text(
        "use crate::Body;\n" + code(exact, 23, 25) + code(exact, 29, 142)
        + "let mut asm = Assembly::new(exact.tolerance, None);\n" + code(exact, 145, 204)
        + code(exact, 247, 248) + "assert!(made.history.is_none() && operands.is_empty());\n"
        + "let _ = from;\nBody::from_record(record)\n}\n" + code(exact, 259, 267))
    (folder / "main.rs").write_bytes((HERE / "backend-reference.rs").read_bytes())


def compare(args):
    """Separate local identity and coverage differences from exchange mismatches."""
    def trace(program):
        raw = subprocess.check_output([program], timeout=180)
        rows = raw.decode().splitlines()
        if len(rows) != 297 or rows[1] != "0":
            raise ValueError(("incomplete trace", program))
        operations = dict(line.split() for line in rows[2:40])
        if len(operations) != 38:
            raise ValueError("operation inventory")
        return rows[0], operations, rows[40:], hashlib.sha256(raw).hexdigest()

    original = trace(args.reference)
    current = trace(args.serial)
    variants = ["serial"]
    for name in ["tbb", "sanitized"]:
        program = getattr(args, name)
        if program:
            if trace(program) != current:
                raise ValueError(("local configurations differ", name))
            variants.append(name)
    if original[2] != current[2] or original[1].keys() != current[1].keys():
        raise ValueError("record or exact exchange mismatch")
    differences = {op: value for op, value in current[1].items() if original[1][op] != value}
    report = dict(solidcraft=REVISION, variants=variants, reference_version=original[0],
                  local_version=current[0], takes_exact=False, operations=38,
                  differing_local_support=differences, box_cases=256, invalid_records=256,
                  invalid_exact_shells=256, record_trace_mismatches=0,
                  reference_sha256=original[3], local_sha256=current[3],
                  scope="single-shell boxes, no history, original validator and assembly")
    raw = json.dumps(report, indent=2) + "\n"
    print(raw, end="")
    if args.output:
        args.output.write_text(raw)


def main():
    """Create an isolated Rust source tree or compare compiled drivers."""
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
