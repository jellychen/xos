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
from tempfile import NamedTemporaryFile, TemporaryDirectory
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


RESOURCE_SAMPLES = {
    "gpu_local_bytes": "Local GPU memory",
    "gdi_objects": "GDI object",
    "user_objects": "USER object",
    "open_resources": "Open resource",
}


def record_usage(result, sample, key, label, ending):
    """Summarize sampled gauges separately from monotonic submission counters."""
    if ending and key == "open_resources" and key not in sample:
        # Earlier fixtures only included the handle count in periodic samples.
        return
    value = sample.get(key, -1)
    usage = result.get(key)
    if type(value) is not int or value < -1:
        raise ValueError(f"Invalid {label} sample")
    if value < 0:
        if usage is not None:
            raise ValueError(f"{label} samples stopped")
        return
    if usage is None:
        usage = result[key] = {"first": value, "peak": value, "samples": 0}
    usage["samples"] += 1
    usage["peak"] = max(usage["peak"], value)
    if ending:
        usage["idle"] = value
        usage["delta"] = value - usage["first"]


def run_endurance(results, name, command, directory, environment, seconds, report, silence=90):
    """Stream milestones to disk so a stalled pump or a driver hang cannot hide for days."""
    started = time.monotonic()
    result = {"name": name, "command": command, "status": "failed", "samples": 0}
    last_update = started
    last = None
    final = None
    target = int(command[command.index("--target-hz") + 1]) if "--target-hz" in command else 0
    counters = ("elapsed_ms", "paced", "resizes", "resize_max_us", "long_intervals")
    try:
        with NamedTemporaryFile(dir=report.parent if report else directory, delete=False,
                                prefix=(report.name if report else "ui") + "-", suffix=".log") as log:
            path = Path(log.name)
            if report:
                result["log"] = str(path.resolve())
                print(f"{name} log {path}", flush=True)
            with path.open("rb") as reader, subprocess.Popen(
                command, cwd=directory, env=environment, stdout=log, stderr=subprocess.STDOUT
            ) as process:
                try:
                    while True:
                        done = process.poll() is not None
                        while True:
                            offset = reader.tell()
                            line = reader.readline()
                            if not line.endswith(b"\n"):
                                reader.seek(offset)
                                break
                            ending = line.startswith(b"SOAK_END ")
                            if not ending and not line.startswith(b"SOAK "):
                                continue
                            sample = json.loads(line.partition(b" ")[2])
                            required = counters if ending else (*counters, "rss_bytes", "open_resources")
                            if final or not isinstance(sample, dict) or any(
                                type(sample.get(k)) is not int or sample[k] < 0 for k in required
                            ) or sample["long_intervals"] > sample["paced"]:
                                raise ValueError("Invalid endurance sample")
                            if last and any(sample[k] < last[k] for k in counters):
                                raise ValueError("Endurance counters moved backwards")
                            elapsed = sample["elapsed_ms"] - (last["elapsed_ms"] if last else 0)
                            frames = sample["paced"] - (last["paced"] if last else 0)
                            # A final sample can coincide with the last heartbeat.
                            if last and not ending and (not elapsed or not frames):
                                raise ValueError("Display-paced frames stopped advancing")
                            if elapsed >= 3000 and sample["resizes"] == (last["resizes"] if last else 0):
                                raise ValueError("Confirmed resizes stopped advancing")
                            if elapsed >= 10000:
                                rate = frames * 1000 / elapsed
                                result["min_interval_fps"] = min(rate, result.get("min_interval_fps", rate))
                                if target and rate < target * .95:
                                    raise ValueError(f"Only {rate:.2f} paced frames/s over {elapsed} ms")
                            for key, label in RESOURCE_SAMPLES.items():
                                record_usage(result, sample, key, label, ending)
                            if ending:
                                result["measurement"] = final = sample
                            else:
                                last = sample
                                result["samples"] += 1
                            last_update = time.monotonic()
                            print(line.decode().strip(), flush=True)
                        now = time.monotonic()
                        if done:
                            break
                        if now - last_update > silence:
                            raise ValueError(f"No endurance heartbeat for {silence}s")
                        if now - started > seconds + 120:
                            raise ValueError("Endurance test exceeded its wall-clock budget")
                        try:
                            process.wait(timeout=min(1., silence / 4))
                        except subprocess.TimeoutExpired:
                            pass
                finally:
                    if process.poll() is None:
                        process.kill()
                    result["exit_code"] = process.wait()
                    reader.seek(max(0, reader.tell() - 4096))
                    result["tail"] = reader.read(8192).decode(errors="replace")
        if result["exit_code"]:
            raise ValueError(f"Endurance process exited with {result['exit_code']}")
        if (not last or not final or now - started < seconds or final["elapsed_ms"] < seconds * 1000
                or final["elapsed_ms"] - last["elapsed_ms"] > 65000):
            raise ValueError("Endurance measurement ended early")
        if not final["resizes"] or final["paced"] < 2 or final["resize_max_us"] >= 2000000:
            raise ValueError("Missing timely resize or display-paced submissions")
        if "PASS native idle, animation, resize and memory checks" not in result["tail"]:
            raise ValueError("Missing final idle and memory verification")
        result["status"] = "passed"
    except (OSError, ValueError) as error:
        result["reason"] = str(error)
    result["seconds"] = round(time.monotonic() - started, 3)
    results.append(result)
    print(f"{result['status'].upper()} {name} {result.get('reason', '')}", flush=True)
    if result["status"] != "passed":
        print(result.get("tail", ""), flush=True)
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
    # Both xmake actions accept a single positional target on xmake 3.0.
    for action, options in (("build", []), ("install", ["-o", str(stage)])):
        for target in TARGETS:
            command = ["xmake", action, *options, target]
            if not run_check(results, f"{action.title()} {target}", command, PROJECT, None, 900):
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


def native_cases(backend, tests, gallery, chat, motion, layout, updates, stability, verify_performance, target_hz=None):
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
            *(["--target-hz", str(target_hz)] if target_hz else []),
        ]
        yield f"Native charts ({renderer})", [tests, "--native-charts", renderer, *arguments]
        yield f"Million-node tree ({renderer})", [tests, "--native-tree-view", renderer, *arguments]
        yield f"Workbench startup ({renderer})", [
            gallery, "--smoke", "--metrics", *(["--" + backend] if linux else []),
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
    report["binary_bytes"] = {file.name: file.stat().st_size for file in binaries}
    report["payload_bytes"] = sum((stage / name).stat().st_size for name in manifest["sha256"])
    if arguments.max_quick_bytes is not None:
        size = Path(quick).stat().st_size
        results.append({"name": "Quick start executable size",
                        "status": "passed" if size <= arguments.max_quick_bytes else "failed",
                        "bytes": size, "budget": arguments.max_quick_bytes})
        print(f"Quick start executable: {size} bytes, budget {arguments.max_quick_bytes}", flush=True)
    environment = {**os.environ, "NXR_UI_SAMPLE_ROOT": str(stage / "share/nxr-ui")}
    backends = {
        "darwin": ("appkit",), "win32": ("win32",), "linux": ("x11", "wayland"),
    }[sys.platform]
    requested = (arguments.backend,) if arguments.backend else backends
    report["backends"] = requested
    report["win32_resize_pixels"] = arguments.win32_resize_pixels
    report["strict_performance"] = arguments.verify_performance
    report["target_hz"] = arguments.target_hz
    displays = {"x11": "DISPLAY", "wayland": "WAYLAND_DISPLAY"}
    with TemporaryDirectory(prefix="nxr-ui-candidate-") as scratch:
        example = Path(scratch) / "example"
        for name, command in (
            ("Shared UI checks", [tests]),
            ("Installed C++ sample", [quick, "--check"]),
            ("Installed XML sample", [quick, "--check", "--xml"]),
            ("Studio layout and error recovery", [studio, "--check"]),
            ("Studio external save and conflict recovery", [studio, "--check-watch", str(Path(scratch) / "watch")]),
            ("Studio application template and IDE schema", [studio, "--new", str(example)]),
            ("Generated application layout", [studio, "--check", str(example / "layout.xml")]),
            ("Animation clock and alignment", [motion]),
            ("C++ and XML layout parity", [layout]),
            ("Properties, events, allocation and virtualization", [updates, "--benchmark"]),
            ("Installed workbench assets and themes", [gallery, "--check"]),
            ("Installed chat assets and interactions", [chat, "--check"]),
        ):
            run_check(results, name, command, scratch, environment, 90)
        if arguments.visual_reference:
            for theme in ("light", "dark"):
                command = [gallery, "--locale", "en", "--state-dir", str(arguments.visual_output / theme),
                           "--state-reference", str(arguments.visual_reference / theme)]
                if theme == "dark":
                    command.append("--dark")
                run_check(results, f"Pixel comparison ({theme})", command, scratch, environment, 300)
        else:
            results.append({"name": "Pixel comparison", "status": "skipped",
                            "reason": "Provide --visual-reference and --visual-output"})
        for backend in requested:
            if not arguments.native:
                results.append({"name": backend, "status": "skipped", "reason": "Pass --native"})
            elif backend in displays and not environment.get(displays[backend]):
                reason = f"{displays[backend]} is unset"
                results.append({"name": backend, "status": "blocked", "reason": reason})
                print(f"BLOCKED {backend} ({reason})", flush=True)
            else:
                for renderer in ("cpu", "gpu"):
                    command = [studio, "--smoke"]
                    if renderer == "cpu":
                        command.append("--cpu")
                    if backend in displays:
                        command.append("--" + backend)
                    run_check(results, f"{backend}: Studio focus and IME ({renderer})",
                              command, scratch, environment, 90)
                for name, command in native_cases(
                    backend, tests, gallery, chat, motion, layout, updates, stability,
                    arguments.verify_performance, arguments.target_hz,
                ):
                    run_check(results, f"{backend}: {name}", command, scratch, environment, 120)
                if backend == "win32":
                    name = "Win32 visible resize edges (static and scrolling)"
                    if arguments.win32_resize_pixels:
                        run_check(results, "Win32 visible edges during slow client drawing",
                                  [tests, "--native-win32-coverage"], scratch, environment, 60)
                        probe = SOURCES / "win32-resize-pixels.py"
                        run_check(results, name, [sys.executable, "-B", str(probe), stability],
                                  scratch, environment, 120)
                    else:
                        results.append({"name": name, "status": "skipped",
                                        "reason": "Pass --win32-resize-pixels on an unobstructed SDR desktop"})
                if arguments.soak_seconds:
                    modes = ("cpu", "gpu") if arguments.soak_renderer == "both" else (arguments.soak_renderer,)
                    for mode in modes:
                        command = [stability, "--native", mode, "--seconds", str(arguments.soak_seconds)]
                        if backend in displays:
                            command.append("--" + backend)
                        if arguments.verify_performance:
                            command.append("--strict")
                        if arguments.target_hz:
                            command.extend(["--target-hz", str(arguments.target_hz)])
                        run_endurance(results, f"{backend}: endurance ({mode})", command, scratch,
                                      environment, arguments.soak_seconds, arguments.report)


def main():
    """Keep the staging tree disposable and optionally write a persistent JSON report."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, help="Existing stage or empty destination for --build")
    parser.add_argument("--build", action="store_true", help="Build and install under run-clean.py")
    parser.add_argument("--native", action="store_true", help="Run the current desktop's native checks")
    parser.add_argument("--win32-resize-pixels", action="store_true",
                        help="Check visible resize edges on an unobstructed Windows SDR desktop")
    parser.add_argument("--backend", choices=("x11", "wayland"), help="Check only this Linux session")
    parser.add_argument("--verify-performance", action="store_true", help="Enforce native frame budgets")
    parser.add_argument("--target-hz", type=int, help="Require this display rate and at least 95%% paced submissions")
    parser.add_argument("--soak-seconds", type=int, default=0, help="Native stress duration per renderer")
    parser.add_argument("--soak-renderer", choices=("cpu", "gpu", "both"), default="both")
    parser.add_argument("--visual-reference", type=Path, help="Approved light/ and dark/ PNG directories")
    parser.add_argument("--visual-output", type=Path, help="New directory for changed PNGs and heatmaps")
    parser.add_argument("--report", type=Path, help="Write a JSON report at this path")
    parser.add_argument("--max-quick-bytes", type=int, help="Maximum installed quick start executable size")
    arguments = parser.parse_args()
    if bool(arguments.visual_reference) != bool(arguments.visual_output):
        parser.error("pair --visual-reference with --visual-output")
    if arguments.visual_reference:
        arguments.visual_reference = arguments.visual_reference.resolve()
        arguments.visual_output = arguments.visual_output.resolve()
        if arguments.visual_output.exists() or arguments.visual_reference in arguments.visual_output.parents:
            parser.error("--visual-output must be a new directory outside the reference tree")
        if not all((arguments.visual_reference / theme).is_dir() for theme in ("light", "dark")):
            parser.error("--visual-reference requires light/ and dark/ subdirectories")
    if arguments.max_quick_bytes is not None and arguments.max_quick_bytes <= 0:
        parser.error("--max-quick-bytes must be a positive byte count")
    if sys.platform not in ("darwin", "win32", "linux"):
        parser.error("the candidate runner supports macOS, Windows and Linux")
    scratch = os.environ.get("NXR_TEST_RUN_DIR")
    if arguments.build and not scratch:
        parser.error("--build must be invoked under benchmark/run-clean.py")
    if not arguments.stage and not arguments.build:
        parser.error("provide --stage or use --build under benchmark/run-clean.py")
    if arguments.backend and (sys.platform != "linux" or not arguments.native):
        parser.error("--backend requires Linux and --native")
    if arguments.win32_resize_pixels and (sys.platform != "win32" or not arguments.native):
        parser.error("--win32-resize-pixels requires Windows and --native")
    if arguments.verify_performance and not arguments.native:
        parser.error("--verify-performance requires --native")
    if arguments.target_hz is not None and (not arguments.verify_performance or
                                            not 1 <= arguments.target_hz <= 1000):
        parser.error("--target-hz requires --verify-performance and 1 to 1000 Hz")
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
    # Keep the complete UTF-8 diagnostics in JSON even on legacy Windows consoles.
    sys.stdout.reconfigure(errors="backslashreplace")
    raise SystemExit(main())
