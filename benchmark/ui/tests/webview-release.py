"""Check an installed UI test binary and its native WebView dependencies."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import struct
import time
import subprocess
from tempfile import TemporaryDirectory


PE_ARCHITECTURES = {0x014C: "x86", 0x8664: "x64", 0xAA64: "arm64"}


def read_pe(path: Path, *, dll: bool) -> str:
    """Read the COFF machine and check whether the file is a DLL or executable."""
    with path.open("rb") as stream:
        dos_header = stream.read(64)
        if len(dos_header) != 64 or dos_header[:2] != b"MZ":
            raise ValueError(f"{path} has an invalid DOS header")
        stream.seek(struct.unpack_from("<I", dos_header, 0x3C)[0])
        pe_header = stream.read(24)
    if len(pe_header) != 24 or pe_header[:4] != b"PE\0\0":
        raise ValueError(f"{path} has an invalid PE header")
    machine = struct.unpack_from("<H", pe_header, 4)[0]
    flags = struct.unpack_from("<H", pe_header, 22)[0]
    if not flags & 0x0002 or bool(flags & 0x2000) != dll or machine not in PE_ARCHITECTURES:
        raise ValueError(f"{path} has an unsupported PE machine or image type")
    return PE_ARCHITECTURES[machine]


def release_profile(scratch: Path) -> None:
    """Allow the WebView2 child processes to finish closing this fixture's private profile."""
    profile = scratch / "profile"
    deadline = time.monotonic() + 20
    while True:
        # Only remove the disposable profile directly beneath this run's scratch directory.
        resolved = profile.resolve()
        if resolved.parent != scratch.resolve() or resolved.name != "profile":
            raise ValueError("Unexpected WebView2 test profile location")
        try:
            shutil.rmtree(profile)
            return
        except OSError as error:
            # Chromium can rename or delete metrics files while closing their handles.
            if isinstance(error, FileNotFoundError) and not profile.exists():
                return
            if getattr(error, "winerror", None) not in (2, 3, 5, 32, 33, 145, 267):
                raise
            if time.monotonic() >= deadline:
                raise
            time.sleep(.1)


def main() -> int:
    """Verify deployment layout and launch the offline native fixture on the target OS."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("test_binary", type=Path, help="Path to the installed ui_tests binary")
    parser.add_argument("--layout-only", action="store_true", help="Check a Windows build without launching it")
    parser.add_argument("--cpu", action="store_true", help="Require CPU rendering in an ordinary window")
    presentation = parser.add_mutually_exclusive_group()
    presentation.add_argument("--backend", choices=("x11", "wayland"), help="Select a Linux backend")
    presentation.add_argument("--layered", action="store_true", help="Check the layered Win32 CPU renderer and browser")
    presentation.add_argument("--layered-gpu", action="store_true", help="Check the layered Win32 GPU renderer and browser")
    args = parser.parse_args()
    binary = args.test_binary.resolve()
    windows_build = binary.suffix.lower() == ".exe"
    try:
        if not binary.is_file():
            raise ValueError(f"Test binary is missing at {binary}")
        if windows_build:
            architecture = read_pe(binary, dll=False)
            loader = binary.with_name("WebView2Loader.dll")
            if read_pe(loader, dll=True) != architecture:
                raise ValueError(f"{loader} does not match the {architecture} executable")
            print(f"WebView2 release layout passed for {architecture}", flush=True)
        if args.layout_only:
            if args.layered or args.layered_gpu or args.backend or args.cpu:
                raise ValueError("A layout-only check does not launch a desktop presentation")
            if not windows_build:
                raise ValueError("The layout-only check expects a Windows executable")
            return 0
        if windows_build and os.name != "nt":
            raise ValueError("The native WebView2 test requires a Windows desktop with Evergreen Runtime")
        if args.cpu and (args.layered or args.layered_gpu):
            raise ValueError("Use --layered for a layered window with CPU rendering")
        command = [str(binary), "--native-web-view"]
        if args.layered or args.layered_gpu:
            if not windows_build:
                raise ValueError("The layered browser check expects a Windows executable")
            command.append("layered-gpu" if args.layered_gpu else "layered")
        elif args.backend:
            command.append(args.backend)
        if args.cpu:
            command.append("--cpu")
        with TemporaryDirectory(prefix="ui-webview-release-") as scratch:
            environment = os.environ.copy()
            if windows_build:
                environment["WEBVIEW2_USER_DATA_FOLDER"] = str(Path(scratch) / "profile")
            try:
                return subprocess.run(command, cwd=scratch, env=environment, timeout=90, check=False).returncode
            finally:
                if windows_build:
                    release_profile(Path(scratch))
    except (OSError, ValueError, subprocess.TimeoutExpired) as error:
        parser.exit(1, f"WebView release check failed: {error}\n")


if __name__ == "__main__":
    raise SystemExit(main())
