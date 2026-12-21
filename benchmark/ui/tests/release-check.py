"""Build or check a relocatable UI release candidate using the installed samples."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
from tempfile import TemporaryDirectory
import time


SOURCES = Path(__file__).resolve().parent
PROJECT = SOURCES.parents[2]
TARGETS = ("ui_tests", "ui_gallery", "ui_chat_demo", "ui_motion_tests", "ui_layout_tests",
           "ui_update_tests", "ui_stability_tests", "ui_quick_start", "ui_studio")
MANIFEST = "candidate.json"


def run_check(results, name, command, directory, environment, timeout):
    """Run one case with bounded time and retain its console diagnostics."""
    started = time.monotonic()
    result = {"name": name, "command": command}
    try:
        process = subprocess.run(
            command, cwd=directory, env=environment, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, timeout=timeout, check=False,
        )
        result.update(
            status="passed" if process.returncode == 0 else "failed",
            exit_code=process.returncode,
            output=process.stdout.decode(errors="replace"),
        )
    except subprocess.TimeoutExpired as error:
        result.update(status="failed", reason=f"Timed out after {timeout}s",
                      output=(error.stdout or b"").decode(errors="replace"))
    except OSError as error:
        result.update(status="failed", reason=str(error))
    result["seconds"] = round(time.monotonic() - started, 3)
    results.append(result)
    print(f"{result['status'].upper()} {name}", flush=True)
    for detail in (result.get("reason"), result.get("output")):
        if detail:
            print(detail.rstrip(), flush=True)
    return result["status"] == "passed"


def hash_payload(stage):
    """Hash the executable and resource payload so a relocated stage can be checked."""
    hashes = {}
    for item in sorted(stage.rglob("*")):
        if item.is_file() and item != stage / MANIFEST:
            with item.open("rb") as stream:
                digest = hashlib.sha256()
                for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                    digest.update(chunk)
            hashes[item.relative_to(stage).as_posix()] = digest.hexdigest()
    return hashes


def build_stage(stage, results):
    """Build the fixtures and install them without inheriting an older payload."""
    stage.mkdir(parents=True, exist_ok=True)
    if any(stage.iterdir()):
        raise ValueError(f"Build requires an empty stage: {stage}")
    for name, command in (
        ("Build candidate", ["xmake", "build", *TARGETS]),
        ("Install candidate", ["xmake", "install", "-o", str(stage), *TARGETS]),
    ):
        if not run_check(results, name, command, PROJECT, None, 900):
            return False
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=PROJECT, text=True).strip()
    changes = subprocess.check_output(["git", "status", "--porcelain"], cwd=PROJECT, text=True)
    manifest = {
        "revision": revision,
        "dirty": bool(changes),
        "system": platform.system(),
        "machine": platform.machine(),
        "sha256": hash_payload(stage),
    }
    (stage / MANIFEST).write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return True


def native_cases(backend, tests, gallery, chat, motion, layout, updates, stability, verify_performance):
    """Use the existing window, input, rendering and offline browser fixtures."""
    linux = backend in ("x11", "wayland")
    arguments = [backend] if linux else []
    specific = {
        "appkit": (
            ("AppKit modals", "--native-appkit-modals"),
            ("AppKit resize", "--native-appkit-resize"),
            ("AppKit maximize and restore", "--native-appkit-maximize"),
            ("AppKit input method", "--native-appkit-ime-sessions"),
            ("AppKit transparent windows and first frame", "--native-appkit-layered"),
            ("AppKit native window backgrounds", "--native-appkit-visual-effects"),
            ("AppKit opt-in file drops", "--native-appkit-file-drop"),
            ("AppKit Metal recovery", "--native-appkit-metal-recovery"),
            ("AppKit accessibility", "--native-appkit-accessibility"),
        ),
        "win32": (
            ("Win32 window and input", "--native-win32-window"),
            ("Win32 GPU tiles", "--native-gpu"),
            ("Win32 accessibility", "--native-win32-accessibility"),
        ),
        "x11": (("X11 window management", "--native-x11-window"),
                ("X11 resize bursts", "--native-x11-resize-burst"),
                ("X11 live DPI", "--native-x11-dpi")),
        "wayland": (),
    }
    yield "Native window and modality", [tests, "--native-window-checks", *arguments]
    yield "Native modal file and color pickers", [tests, "--native-file-picker", *arguments]
    yield "Native frame coalescing", [tests, "--native-frame-coalescing", *arguments]
    yield "Native GIF playback and completion", [tests, "--native-gif", *arguments]
    for label, mode in specific[backend]:
        yield label, [tests, mode]
    browser = [sys.executable, "-B", str(SOURCES / "webview-release.py"), tests]
    browser_backend = ["--backend", backend] if linux else []
    yield "Offline WebView with CPU rendering", [*browser, *browser_backend, "--cpu"]
    yield "Offline WebView with GPU rendering", [*browser, *browser_backend]
    if backend == "win32":
        yield "Layered WebView2 with CPU rendering", [*browser, "--layered"]
        yield "Layered WebView2 with GPU rendering", [*browser, "--layered-gpu"]
    selector = ["--" + backend] if linux else []
    yield "Native GPU compositing parity", [updates, "--parity", *selector]
    if linux:
        for phase in ("swap-initial", "swap-mapped", "bind-mapped"):
            yield f"EGL recovery ({phase})", [tests, "--native-egl-recovery", backend, phase]
    for renderer in ("cpu", "gpu"):
        args = ["--native", renderer, *selector]
        yield f"C++ and XML ({renderer})", [layout, *args]
        yield f"Animated reflow ({renderer})", [motion, *args]
        yield f"Idle, resizing and memory ({renderer})", [
            stability, *args, *(["--strict"] if verify_performance else []),
        ]
        yield f"Native charts ({renderer})", [tests, "--native-charts", renderer, *arguments]
        yield f"Million-node tree ({renderer})", [tests, "--native-tree-view", renderer, *arguments]
        yield f"Workbench startup ({renderer})", [
            gallery, "--smoke", *(["--" + backend] if linux else []),
            *(["--cpu"] if renderer == "cpu" else []),
        ]
        yield f"Rolling chat ({renderer})", [
            chat, "--renderer", renderer,
            "--benchmark-native" if linux else "--benchmark-native-input",
            *arguments, "--rolling", *(["--verify-performance"] if verify_performance else []),
        ]


def check_stage(stage, arguments, results, report):
    """Validate package contents and run fixtures from an empty working directory."""
    manifest = json.loads((stage / MANIFEST).read_text(encoding="utf-8"))
    if not isinstance(manifest, dict) or not manifest.get("revision"):
        raise ValueError("Invalid installation manifest")
    report["candidate"] = manifest
    target = manifest.get("system")
    if target != platform.system():
        raise ValueError(f"Candidate targets {target}, current host is {platform.system()}")
    if manifest.get("sha256") != hash_payload(stage):
        raise ValueError("Candidate files differ from the installation manifest")
    suffix = ".exe" if sys.platform == "win32" else ""
    binaries = [stage / "bin" / (target + suffix) for target in TARGETS]
    for file in binaries:
        if not file.is_file():
            raise ValueError(f"Missing installed binary: {file}")
    tests, gallery, chat, motion, layout, updates, stability, quick, studio = map(str, binaries)
    environment = {**os.environ, "NXR_UI_SAMPLE_ROOT": str(stage / "share/nxr-ui")}
    backends = {
        "darwin": ("appkit",), "win32": ("win32",), "linux": ("x11", "wayland"),
    }[sys.platform]
    requested = (arguments.backend,) if arguments.backend else backends
    report["backends"] = requested
    report["strict_performance"] = arguments.verify_performance
    displays = {"x11": "DISPLAY", "wayland": "WAYLAND_DISPLAY"}
    with TemporaryDirectory(prefix="nxr-ui-candidate-") as scratch:
        for name, command in (
            ("Shared UI checks", [tests]),
            ("Installed C++ sample", [quick, "--check"]),
            ("Installed XML sample", [quick, "--check", "--xml"]),
            ("Studio layout and error recovery", [studio, "--check"]),
            ("Animation clock and alignment", [motion]),
            ("C++ and XML layout parity", [layout]),
            ("Properties, events, allocation and virtualization", [updates, "--benchmark"]),
            ("Installed workbench assets and themes", [gallery, "--check"]),
            ("Installed chat assets and interactions", [chat, "--check"]),
        ):
            run_check(results, name, command, scratch, environment, 90)
        for backend in requested:
            if not arguments.native:
                results.append({"name": backend, "status": "skipped", "reason": "Pass --native"})
            elif backend in displays and not environment.get(displays[backend]):
                reason = f"{displays[backend]} is unset"
                results.append({"name": backend, "status": "blocked", "reason": reason})
                print(f"BLOCKED {backend} ({reason})", flush=True)
            else:
                for name, command in native_cases(
                    backend, tests, gallery, chat, motion, layout, updates, stability,
                    arguments.verify_performance,
                ):
                    run_check(results, f"{backend}: {name}", command, scratch, environment, 120)
                if arguments.soak_seconds:
                    modes = ("cpu", "gpu") if arguments.soak_renderer == "both" else (arguments.soak_renderer,)
                    for mode in modes:
                        command = [stability, "--native", mode, "--seconds", str(arguments.soak_seconds)]
                        if backend in displays:
                            command.append("--" + backend)
                        if arguments.verify_performance:
                            command.append("--strict")
                        run_check(results, f"{backend}: endurance ({mode})", command, scratch,
                                  environment, arguments.soak_seconds + 120)


def main():
    """Keep the staging tree disposable and optionally write a persistent JSON report."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, help="Existing stage or empty destination for --build")
    parser.add_argument("--build", action="store_true", help="Build and install under run-clean.py")
    parser.add_argument("--native", action="store_true", help="Run the current desktop's native checks")
    parser.add_argument("--backend", choices=("x11", "wayland"), help="Check only this Linux session")
    parser.add_argument("--verify-performance", action="store_true", help="Enforce native frame budgets")
    parser.add_argument("--soak-seconds", type=int, default=0, help="Native stress duration per renderer")
    parser.add_argument("--soak-renderer", choices=("cpu", "gpu", "both"), default="both")
    parser.add_argument("--report", type=Path, help="Write a JSON report at this path")
    arguments = parser.parse_args()
    if sys.platform not in ("darwin", "win32", "linux"):
        parser.error("the candidate runner supports macOS, Windows and Linux")
    scratch = os.environ.get("NXR_TEST_RUN_DIR")
    if arguments.build and not scratch:
        parser.error("--build must be invoked under benchmark/run-clean.py")
    if not arguments.stage and not arguments.build:
        parser.error("provide --stage or use --build under benchmark/run-clean.py")
    if arguments.backend and (sys.platform != "linux" or not arguments.native):
        parser.error("--backend requires Linux and --native")
    if arguments.verify_performance and not arguments.native:
        parser.error("--verify-performance requires --native")
    if not 0 <= arguments.soak_seconds <= 31536000 or (arguments.soak_seconds and not arguments.native):
        parser.error("--soak-seconds requires --native and 1 to 31536000 seconds")
    stage = (arguments.stage or Path(scratch) / "ui-release").resolve()
    results = []
    report = {"host": platform.platform(), "checks": results, "soak_seconds": arguments.soak_seconds,
              "soak_renderer": arguments.soak_renderer if arguments.soak_seconds else None}
    try:
        if not arguments.build or build_stage(stage, results):
            check_stage(stage, arguments, results, report)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        results.append({"name": "Candidate setup", "status": "failed", "reason": str(error)})
        print(f"FAIL Candidate setup ({error})", file=sys.stderr, flush=True)
    statuses = {result["status"] for result in results}
    report["status"] = ("failed" if "failed" in statuses else
                        "incomplete" if statuses & {"blocked", "skipped"} else "passed")
    if arguments.report:
        arguments.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"Candidate status: {report['status']}", flush=True)
    return int(bool(statuses & {"failed", "blocked"}))


if __name__ == "__main__":
    raise SystemExit(main())
