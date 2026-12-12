"""Build IPC, verify the extracted SDK, and optionally write a release ZIP and SHA-256."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile


def package_name(fields: dict[str, str]) -> str:
    """Name the package from the CMake target rather than the machine running this script."""
    target = fields["compiler_target"]
    identity = [
        fields["version"],
        fields["system"],
        target or fields["architecture"] or "unspecified-arch",
        fields["compiler"],
        fields["compiler_version"],
        fields["configuration"],
        fields["flavor"],
    ]
    return "XOSIpc-" + "-".join(re.sub(r"[^a-zA-Z0-9._+-]+", "+", part) for part in identity)


def publish(archive: Path, output: Path) -> Path:
    """Publish the validated archive and checksum together without replacing a release."""
    output.mkdir(parents=True, exist_ok=True)
    destination = output / archive.stem
    if destination.exists():
        raise FileExistsError(f"Release already exists: {destination}")
    with TemporaryDirectory(prefix=".ipc-release-", dir=output) as temporary:
        ready = Path(temporary) / archive.stem
        ready.mkdir()
        shutil.copyfile(archive, ready / archive.name)
        digest = hashlib.sha256(archive.read_bytes()).hexdigest()
        (ready / "SHA256SUMS").write_text(f"{digest}  {archive.name}\n", encoding="ascii")
        ready.rename(destination)
    return destination / archive.name


def check(args: argparse.Namespace, work: Path, socket_dir: Path) -> None:
    """Exercise an installed package from an unrelated build and extraction directory."""
    benchmark = Path(__file__).resolve().parent
    source = benchmark.parents[1] / "components" / "ipc"
    producer = work / "producer"
    installed = work / "install"
    consumer = work / "consumer"
    extracted = work / "extracted SDK"
    config = ["-DCMAKE_BUILD_TYPE=Release", *["-D" + item for item in args.definitions]]
    if args.toolchain:
        config += ["--toolchain", str(args.toolchain.resolve())]
    if args.generator:
        config += ["-G", args.generator]
    if args.architecture:
        config += ["-A", args.architecture]

    def run(*command: str) -> None:
        subprocess.run(command, cwd=work, check=True)

    run("cmake", "-S", str(source), "-B", str(producer), *config,
        f"-DXOS_IPC_STUB={'ON' if args.stub else 'OFF'}")
    run("cmake", "--build", str(producer), "--config", "Release")
    run("cmake", "--install", str(producer), "--config", "Release", "--prefix", str(installed))
    metadata = list(installed.rglob("xos/ipc/sdk.txt"))
    if len(metadata) != 1:
        raise RuntimeError("The installed SDK must contain exactly one target metadata file.")
    fields = dict(line.split("=", 1) for line in metadata[0].read_text(encoding="utf-8").splitlines())
    backend = fields.get("flavor")
    expected = "stub" if args.stub else args.expect
    if backend not in ("native", "stub") or (expected and backend != expected):
        raise RuntimeError(f"Unexpected IPC backend {backend!r} for {fields['system']}.")
    archive = work / (package_name(fields) + ".zip")
    with ZipFile(archive, "w", ZIP_DEFLATED) as bundle:
        for file in sorted(installed.rglob("*")):
            if file.is_file():
                bundle.write(file, file.relative_to(installed))
    shutil.rmtree(installed)
    with ZipFile(archive) as bundle:
        bundle.extractall(extracted)

    packages = list(extracted.rglob("XOSIpcConfig.cmake"))
    if len(packages) != 1:
        raise RuntimeError("The extracted SDK must contain exactly one CMake package.")
    consumer_source = work / "downstream source"
    shutil.copytree(benchmark / "sdk-consumer", consumer_source)
    test_args = "--stub" if backend == "stub" else f"--native;{socket_dir}"
    run("cmake", "-S", str(consumer_source), "-B", str(consumer), *config,
        f"-DXOS_IPC_SDK_DIR={packages[0].parent}", f"-DXOS_IPC_TEST_ARGS={test_args}")
    run("cmake", "--build", str(consumer), "--config", "Release")
    if args.build_only:
        print("SDK extraction and downstream build passed. Runtime was skipped.")
        return
    test = ["ctest", "--test-dir", str(consumer), "-C", "Release"]
    listing = subprocess.check_output([*test, "--show-only=json-v1"], cwd=work, text=True)
    if not json.loads(listing)["tests"]:
        raise RuntimeError("No runnable SDK tests. Configure an emulator or use --build-only.")
    run(*test, "--output-on-failure")
    if args.output:
        destination = publish(archive, args.output.resolve())
        print(f"Verified SDK: {destination}")
        print(f"SHA-256: {destination.with_name('SHA256SUMS')}")
    else:
        print("SDK extraction and downstream runtime checks passed.")


def main() -> int:
    """Read release options and keep intermediate files outside the source tree."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, help="Directory for runtime-verified release packages")
    parser.add_argument("--stub", action="store_true", help="Verify the explicit unsupported SDK")
    parser.add_argument("--expect", choices=("native", "stub"),
                        help="Require the automatically selected backend to match")
    parser.add_argument("--build-only", action="store_true", help="Skip runtime on cross builds")
    parser.add_argument("--toolchain", type=Path, help="CMake toolchain file")
    parser.add_argument("--generator", help="CMake generator, such as Ninja")
    parser.add_argument("--architecture", help="CMake generator architecture, such as ARM64")
    parser.add_argument("-D", dest="definitions", action="append", default=[],
                        metavar="NAME=VALUE", help="Additional CMake cache entry")
    args = parser.parse_args()
    if args.stub and args.expect == "native":
        parser.error("--stub is incompatible with --expect native")
    if args.build_only and args.output:
        parser.error("--output requires a successful runtime check")
    try:
        with TemporaryDirectory(prefix="xos-ipc-release-") as work:
            # Native Unix addresses must fit in sockaddr_un, even when TMPDIR is long.
            with TemporaryDirectory(prefix="xos-i-", dir="/tmp" if os.name == "posix" else None) as sock:
                check(args, Path(work), Path(sock))
    except subprocess.CalledProcessError as error:
        print(f"IPC SDK verification failed in {error.cmd[0]}.", file=sys.stderr)
        return error.returncode if error.returncode > 0 else 128 - error.returncode
    except (OSError, RuntimeError) as error:
        print(f"IPC SDK verification failed: {error}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("IPC SDK verification cancelled.", file=sys.stderr)
        return 130
    return 0


if __name__ == "__main__":
    sys.exit(main())
