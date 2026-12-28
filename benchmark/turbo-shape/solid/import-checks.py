"""Replay pinned SolidCraft import adapters and exchange raw DEFLATE payloads."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import zlib


HERE = Path(__file__).resolve().parent
REVISION = "2e34587e1c246dbce92b509ae07a7022344798c8"
SOURCES = {
    "checks": ("crates/kernel-solidcore/src/step_in/checks.rs",
               "702925cd2589a6e9f5023c0edea470b12487b21d"),
    "store": ("crates/kernel-solidcore/src/step_in/store.rs",
              "0e4636e8385cc2c7d90715b0cc7a5ea6f7b8ea4e"),
    "import_cache": ("crates/io/src/design/import_cache.rs",
                     "67cd7ba4c6f1487404a1ed66f2aa30a75b1c9b33"),
    "import": ("crates/kernel-api/src/import.rs",
               "424031e3daba3732440219fcb93ba8daddeee4a5"),
    "stop": ("crates/smlib/src/stop.rs",
             "703cdb47fb256bc15169aa878ecb6b10fbe1b11d"),
    "kernel": ("solidcore/crates/solidcore-kernel/src/kernel.rs",
               "a989dd88a4174b75d575789f88d701723a31daee"),
}


def prepare(root, project):
    """Assemble only the original adapter methods and their required support types."""
    sources = {}
    for name, (path, digest) in SOURCES.items():
        source = root / path
        if not source.is_file():
            source = root / (name + ".rs")
        data = source.read_bytes()
        if hashlib.sha1(f"blob {len(data)}\0".encode() + data).hexdigest() != digest:
            raise ValueError("unexpected source " + str(source))
        sources[name] = data.decode().splitlines(keepends=True)

    def lines(name, first, last):
        return "".join(sources[name][first - 1:last])

    folder = project / "src"
    folder.mkdir(parents=True, exist_ok=True)
    (project / "Cargo.toml").write_text(
        '[package]\nname="import-replay"\nversion="0.1.0"\nedition="2021"\n'
        '[dependencies]\nsha2="=0.10.9"\nserde_json="=1.0.157"\n'
        'log="=0.4.34"\nflate2="=1.1.10"\n')
    (folder / "main.rs").write_bytes((HERE / "import-reference.rs").read_bytes())
    (folder / "import.rs").write_text(
        "use std::sync::Arc;\nuse crate::ImportIssue;\n"
        + lines("import", 136, 142) + lines("import", 169, 176)
        + lines("import", 396, 403))
    # Only the default token is constructed by running_for_tests. Omit the optional
    # proof observer together with its unreachable branch to avoid the geometry crate.
    (folder / "stop.rs").write_text(
        "use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};\n"
        + lines("stop", 16, 16) + lines("kernel", 1977, 1984)
        + lines("kernel", 1987, 2019) + lines("kernel", 2195, 2197)
        + lines("kernel", 2201, 2204) + "}\n" + lines("stop", 24, 66) + "}\n")
    (folder / "checks.rs").write_text(
        "use crate::{ImportIssue, ImportHeals, import::ImportCheckStage};\n"
        + lines("checks", 22, 25) + lines("checks", 325, 333)
        + lines("checks", 416, 464) + "impl Shared {\n"
        + lines("checks", 490, 503) + lines("checks", 529, 541) + "}\n"
        + lines("checks", 561, 621) + lines("checks", 640, 647)
        + lines("checks", 693, 705) + lines("checks", 720, 724)
        + lines("checks", 757, 764) + lines("checks", 778, 786) + "}\n")
    (folder / "cache.rs").write_text(
        "use sha2::{Digest,Sha256};\nuse std::io::{Read, Result};\n"
        "fn max_expanded() -> usize { 16 << 20 }\n"
        "fn invalid(e: impl std::fmt::Display) -> std::io::Error { "
        "std::io::Error::other(e.to_string()) }\n"
        + lines("import_cache", 4, 5) + lines("import_cache", 9, 13)
        + lines("import_cache", 87, 96) + lines("import_cache", 163, 170)
        + lines("import_cache", 182, 217) + lines("import_cache", 378, 411)
        + "}\n" + lines("import_cache", 425, 444)
        + lines("store", 75, 76) + "pub(super) " + lines("store", 77, 81)
        + "pub(super) fn store(path: PathBuf) -> impl crate::ImportStore { "
        'StepStore { cache: ImportCache::new(path), identity: "step-test".into() } }\n')


def run(program, *args):
    """Fail on any nonzero exit, including an aborted native assertion."""
    return subprocess.check_output([program, *args], timeout=180)


def streams(program):
    """Require an independent decoder to consume exactly one complete raw stream."""
    raw = run(program, "streams")
    offset = 0
    for i in range(4096):
        line = raw.index(b"\n", offset)
        size, packed = map(int, raw[offset:line].split())
        offset = line + 1
        source = raw[offset:offset + size]
        offset += size
        decoder = zlib.decompressobj(-15)
        result = decoder.decompress(raw[offset:offset + packed], size + 1)
        if len(source) != size or result != source or not decoder.eof or decoder.unused_data:
            raise ValueError(("bad DEFLATE stream", i))
        offset += packed
    if offset != len(raw):
        raise ValueError("unexpected DEFLATE suffix")
    return hashlib.sha256(raw).hexdigest()


def compare(args):
    """Compare every lifecycle field, every key and both directions of the byte store."""
    programs = {key: getattr(args, key) for key in ("serial", "tbb", "sanitized")
                if getattr(args, key)}
    evidence = {}
    expected = {}
    for command, count in (("keys", 10000), ("checks", 4097)):
        raw = run(args.reference, command)
        if raw.count(b"\n") != count:
            raise ValueError(("short Rust trace", command))
        expected[command] = raw
        evidence[command] = hashlib.sha256(raw).hexdigest()
    digest = None
    for name, program in programs.items():
        for command, reference in expected.items():
            actual = run(program, command)
            if actual != reference:
                for index, (a, b) in enumerate(zip(actual.splitlines(), reference.splitlines(),
                                                   strict=True)):
                    if a != b:
                        raise ValueError((name, command, index, a, b))
                raise ValueError(("different line endings", name, command))
        value = streams(program)
        if digest and digest != value:
            raise ValueError("different streams across backends")
        digest = value
        with tempfile.TemporaryDirectory() as tmp:
            for i, (writer, reader) in enumerate(((args.reference, program),
                                                   (program, args.reference))):
                folder = Path(tmp) / str(i)
                if run(writer, "write", folder) != b"step-test 128\n":
                    raise ValueError(("write", name, i))
                if len(list(folder.glob("*.step-import"))) != 128:
                    raise ValueError(("incomplete publication", name, i))
                if run(reader, "read", folder) != b"step-test 128\n":
                    raise ValueError(("read", name, i))
            if run(program, "smoke", Path(tmp) / "local") != b"ok\n":
                raise ValueError(("smoke", name))
    report = dict(solidcraft=REVISION, backends=list(programs), key_cases=10000,
                  lifecycle_cases=4097, exchanged_per_direction=128, zlib_streams=4096,
                  reference_sha256=evidence, stream_sha256=digest, mismatches=0,
                  scope="STEP byte store and shared check state, excluding conversion and healing")
    output = json.dumps(report, indent=2) + "\n"
    if args.output:
        args.output.write_text(output)
    print(output, end="")


def main():
    """Generate a temporary Rust reference or replay a prepared comparison."""
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(required=True)
    build = commands.add_parser("prepare")
    build.add_argument("root", type=Path)
    build.add_argument("project", type=Path)
    build.set_defaults(run=lambda args: prepare(args.root, args.project))
    replay = commands.add_parser("compare")
    for name in ("reference", "serial", "tbb", "sanitized", "output"):
        replay.add_argument("--" + name, type=Path, required=name in ("reference", "serial"))
    replay.set_defaults(run=compare)
    args = parser.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
