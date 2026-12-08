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
    options = parser.parse_args()
    if sys.platform != "win32":
        parser.error("the suite requires a Windows desktop session")

    if not run("Build UI tests", ["build", "ui_tests"]) or not run(
        "Build chat benchmark", ["build", "ui_chat_demo"]
    ):
        return 1

    checks = [
        ("Shared UI checks", ["run", "ui_tests"]),
        ("Win32 window, input and clock recovery", ["run", "ui_tests", "--native-win32-window"]),
        ("Win32 UI Automation", ["run", "ui_tests", "--native-win32-accessibility"]),
        ("Native frame and animation", ["run", "ui_tests", "--native"]),
        ("Native frame coalescing", ["run", "ui_tests", "--native-frame-coalescing"]),
        ("Native GPU tiles and teardown", ["run", "ui_tests", "--native-gpu"]),
    ]
    for renderer in ("cpu", "gpu"):
        arguments = ["run", "ui_chat_demo", "--renderer", renderer, "--benchmark-native-input"]
        if options.extended:
            arguments.append("--200k")
        arguments.append("--rolling")
        if options.verify_performance:
            arguments.append("--verify-performance")
        checks.append((f"Win32 rolling chat ({renderer})", arguments))

    passed = True
    for label, arguments in checks:
        passed &= run(label, arguments)
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
