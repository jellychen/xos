"""Run UI regression checks and the rolling-chat benchmark on a Windows desktop."""

from __future__ import annotations

import argparse
import subprocess
import sys


def run(label: str, arguments: list[str]) -> bool:
    """Run one xmake command and report its result."""
    print(f"\n{label}", flush=True)
    try:
        status = subprocess.run(["xmake", *arguments], check=False).returncode
    except OSError as error:
        print(f"FAIL {label} ({error})", file=sys.stderr, flush=True)
        return False
    if status == 0:
        print(f"PASS {label}", flush=True)
        return True
    print(f"FAIL {label} (exit {status})", file=sys.stderr, flush=True)
    return False


def main() -> int:
    """Build once, then aggregate the results of the independent checks."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--verify-performance", action="store_true", help="Enforce the display-relative budgets"
    )
    parser.add_argument("--200k", dest="extended", action="store_true", help="Use 200,000 rows per list")
    parser.add_argument(
        "--layered-gpu",
        action="store_true",
        help="Require Direct3D transparent windows and benchmark both transparent renderers",
    )
    parser.add_argument(
        "--webview2",
        action="store_true",
        help="Require the configured WebView2 SDK and exercise offline page resizing",
    )
    options = parser.parse_args()
    if sys.platform != "win32":
        parser.error("the suite requires a Windows desktop session")

    for target in ("ui_tests", "ui_motion_tests", "ui_chat_demo", "ui_layout_tests",
                   "ui_update_tests", "ui_stability_tests"):
        if not run(f"Build {target}", ["build", target]):
            return 1

    checks = [
        ("Shared UI checks", ["run", "ui_tests"]),
        ("Display clock, resize and motion", ["run", "ui_motion_tests"]),
        ("Win32 window, input and clock recovery", ["run", "ui_tests", "--native-win32-window"]),
        ("Win32 UI Automation", ["run", "ui_tests", "--native-win32-accessibility"]),
        ("Native frame and animation", ["run", "ui_tests", "--native"]),
        ("Native animation playback", ["run", "ui_tests", "--native-animation"]),
        ("Native frame coalescing", ["run", "ui_tests", "--native-frame-coalescing"]),
        ("Native window messages", ["run", "ui_tests", "--native-window-messages"]),
        ("Native modal file and color pickers", ["run", "ui_tests", "--native-file-picker"]),
        ("Native GPU tiles and teardown", ["run", "ui_tests", "--native-gpu"]),
        ("Native charts (cpu)", ["run", "ui_tests", "--native-charts", "cpu"]),
        ("Native charts (gpu)", ["run", "ui_tests", "--native-charts", "gpu"]),
    ]
    checks.extend([
        ("Declarative layout parity", ["run", "ui_layout_tests"]),
        ("Property, event and allocation limits", ["run", "ui_update_tests"]),
        ("GPU compositing parity", ["run", "ui_update_tests", "--parity"]),
    ])
    for mode in ("cpu", "gpu"):
        checks.extend([
            (f"Win32 code/XML ({mode})", ["run", "ui_layout_tests", "--native", mode]),
            (f"Win32 animated reflow ({mode})", ["run", "ui_motion_tests", "--native", mode]),
            (f"Win32 idle and resize ({mode})", ["run", "ui_stability_tests", "--native", mode,
                                                 *(["--strict"] if options.verify_performance else [])]),
        ])
    if options.webview2:
        browser = ["run", "ui_tests", "--native-web-view"]
        checks.extend([
            ("WebView2 HWND resize (CPU)", [*browser, "--cpu"]),
            ("WebView2 HWND resize (GPU)", browser),
            ("WebView2 composition resize (CPU)", [*browser, "layered"]),
        ])
        if options.layered_gpu:
            checks.append(("WebView2 composition resize (GPU)", [*browser, "layered-gpu"]))
    if options.layered_gpu:
        checks.append(
            (
                "Win32 transparent GPU paint, resize and tiles",
                ["run", "ui_tests", "--native-win32-layered", "gpu"],
            )
        )
    for layered in (False, True) if options.layered_gpu else (False,):
        for renderer in ("cpu", "gpu"):
            arguments = ["run", "ui_chat_demo", "--renderer", renderer]
            if layered:
                arguments.append("--layered")
            arguments.append("--benchmark-native-input")
            if options.extended:
                arguments.append("--200k")
            arguments.append("--rolling")
            if options.verify_performance:
                arguments.append("--verify-performance")
            label = "Win32 transparent rolling chat" if layered else "Win32 rolling chat"
            checks.append((f"{label} ({renderer})", arguments))

    passed = True
    for label, arguments in checks:
        passed &= run(label, arguments)
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
