"""Build external LayerFS probes in a disposable directory, independently of Strata."""

from __future__ import annotations

import argparse
import csv
import json
import os
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile


def build(checkout: Path, environment: dict[str, str]) -> dict[str, Path]:
    """Resolve library paths from Cargo's artifact events across toolchain layouts."""
    command = [
        "cargo", "build", "--locked", "--release", "-p", "layerfs-api",
        "--message-format=json-render-diagnostics",
    ]
    result = subprocess.run(
        command, cwd=checkout, env=environment, stdout=subprocess.PIPE, text=True, check=True,
    )
    libraries: dict[str, Path] = {}
    for line in result.stdout.splitlines():
        event = json.loads(line)
        if event["reason"] != "compiler-artifact":
            continue
        for filename in event["filenames"]:
            library = Path(filename)
            if library.suffix == ".rlib":
                libraries[event["target"]["name"]] = library
    return libraries


def compile_probe(
    name: str, checkout: Path, scratch: Path, libraries: dict[str, Path],
    environment: dict[str, str],
) -> Path:
    """Use the upstream VFS harness or public JSON API without vendoring either one."""
    source = Path(__file__).with_name(name + ".rs")
    template = source.read_text(encoding="utf-8")
    support = checkout / "engine/crates/layerfs-vfs/tests/support"
    rust = scratch / source.name
    sdk = name in ("layerfs-probe", "layerfs-receipt", "layerfs-branch")
    if not sdk and name != "layerfs-codec":
        helper = source.with_name("workspace.rs")
        (scratch / helper.name).write_bytes(helper.read_bytes())
    rust.write_text(template.replace("LAYERFS_SUPPORT", support.as_posix()), encoding="utf-8")
    output = scratch / name
    arguments = ["rustc", "--edition", "2021", "-O", str(rust), "-o", str(output)]
    if sdk:
        dependencies = ["layerfs_api"]
    elif name == "layerfs-codec":
        dependencies = ["layerfs_content", "layerfs_storage"]
    else:
        dependencies = ["layerfs_vfs", "layerfs_overlay", "layerfs_content", "layerfs_telemetry"]
    if name == "layerfs-receipt":
        dependencies.append("layerfs_protocol")
        obj = scratch / "receipt-io.o"
        subprocess.run(["c++", "-std=c++20", "-O2", "-fno-exceptions", "-c",
                        str(source.with_name("receipt-io.cc").resolve()), "-o", str(obj)],
                       check=True, env=environment)
        arguments.extend(["-C", f"link-arg={obj}", "-l", "c++" if sys.platform == "darwin" else "stdc++"])
    for library in dependencies:
        arguments.extend(["--extern", f"{library}={libraries[library]}"])
    # Cargo also emits native and transitive artifacts outside the reported rlib set.
    release = Path(environment["CARGO_TARGET_DIR"]) / "release"
    directories = {path.parent for path in libraries.values()}
    directories.update(path for path in release.glob("build/**/out") if path.is_dir())
    if (release / "deps").is_dir():
        directories.add(release / "deps")
    for directory in sorted(directories):
        arguments.extend(["-L", str(directory)])
    if sys.platform == "darwin" and sdk:
        arguments.extend(["-lframework=Security", "-lframework=CoreFoundation"])
    subprocess.run(arguments, cwd=checkout, env=environment, check=True)
    return output


def probe(
    name: str, checkout: Path, scratch: Path, libraries: dict[str, Path],
    environment: dict[str, str], rounds: int, records: list[tuple],
) -> None:
    """Run each release probe in independent temporary homes."""
    output = compile_probe(name, checkout, scratch, libraries, environment)
    medians: dict[str, list[float]] = {}
    for group in range(1, rounds + 1):
        with tempfile.TemporaryDirectory(dir=scratch) as workdir:
            run = subprocess.run(
                [str(output), workdir], cwd=workdir, env={**environment, "TMPDIR": workdir},
                check=True, text=True, stdout=subprocess.PIPE,
            )
        if name == "layerfs-stress":
            print(run.stdout, end="", flush=True)
            return
        rates: dict[str, list[float]] = {}
        for line in run.stdout.splitlines():
            operation, value = line.split()
            rates.setdefault(operation, []).append(float(value.removesuffix("/s")))
        for operation, samples in rates.items():
            if len(samples) != 3:
                raise RuntimeError(f"missing measurements for {operation}")
            for trial, rate in enumerate(samples, start=1):
                records.append((name, group, trial, operation, rate))
            medians.setdefault(operation, []).append(statistics.median(samples))
    for operation, samples in medians.items():
        if len(samples) != rounds:
            raise RuntimeError(f"missing measurements for {operation}")
        print(f"{name} {operation} {statistics.median(samples):.3f}", flush=True)


def main() -> None:
    """Take an existing checkout and isolate all generated files and test homes."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path)
    parser.add_argument("--rounds", type=int, default=1, help="groups of three repetitions")
    parser.add_argument("--sdk-rounds", type=int, help="override the group count for the JSON API")
    parser.add_argument("--vfs-only", action="store_true", help="skip the separate JSON API probe")
    parser.add_argument("--defaults", action="store_true", help="use upstream Bench::new cache")
    parser.add_argument("--stress", action="store_true", help="also run three concurrent trials")
    parser.add_argument("--branches", action="store_true", help="measure the public branch API only")
    parser.add_argument("--bulk", action="store_true", help="also test a 256 MiB file")
    parser.add_argument("--multi", action="store_true", help="also test alternating file writes")
    mixed = parser.add_mutually_exclusive_group()
    mixed.add_argument("--mixed", action="store_true", help="also time cross-file read/write pairs")
    mixed.add_argument("--mixed-long", action="store_true", help="only time 65,536 mixed pairs")
    parser.add_argument("--samples", type=Path, help="write individual VFS and SDK rates to CSV")
    args = parser.parse_args()
    if args.rounds < 1 or (args.sdk_rounds is not None and args.sdk_rounds < 1):
        parser.error("rounds must be positive")
    checkout = args.checkout.resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="strata-layerfs-") as directory:
        scratch = Path(directory)
        environment = {
            **os.environ, "CARGO_TARGET_DIR": str(scratch / "build"),
            "LAYERFS_CALLER": "strata-test", "TMPDIR": str(scratch),
        }
        if args.defaults:
            environment["STRATA_LAYER_DEFAULTS"] = "1"
        else:
            environment.pop("STRATA_LAYER_DEFAULTS", None)
        libraries = build(checkout, environment)
        records: list[tuple] = []
        names = ["layerfs-vfs"] if args.vfs_only else ["layerfs-vfs", "layerfs-probe"]
        if args.stress:
            names.append("layerfs-stress")
        if args.bulk:
            names.append("layerfs-bulk")
        if args.multi:
            names.append("layerfs-multi")
        environment.pop("STRATA_TEST_MIXED_LONG", None)
        if args.mixed_long:
            environment["STRATA_TEST_MIXED_LONG"] = "1"
            names = ["layerfs-mixed"]
        elif args.mixed:
            names.append("layerfs-mixed")
        if args.branches:
            names = ["layerfs-branch"]
        for name in names:
            rounds = args.rounds
            if name in ("layerfs-bulk", "layerfs-stress"):
                rounds = 1
            elif name == "layerfs-probe" and args.sdk_rounds is not None:
                rounds = args.sdk_rounds
            probe(name, checkout, scratch, libraries, environment, rounds, records)
        if args.samples:
            with args.samples.open("w", encoding="utf-8", newline="") as output:
                writer = csv.writer(output, lineterminator="\n")
                writer.writerow(("probe", "group", "trial", "operation", "rate"))
                writer.writerows(records)


if __name__ == "__main__":
    main()
