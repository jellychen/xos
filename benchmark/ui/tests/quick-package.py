"""Check the complete installed quick-start payload independently of the full SDK."""
import argparse
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
from tempfile import TemporaryDirectory


def verify(stage, budget, require_webview):
    if not stage.is_dir():
        raise ValueError(f"Missing install directory {stage}")
    files = {}
    for path in sorted(stage.rglob("*")):
        if path.is_symlink():
            raise ValueError(f"Use self-contained files in the install directory: {path}")
        if path.is_file():
            files[path.relative_to(stage).as_posix()] = path.stat().st_size
    executable = "bin/ui_quick_start" + (".exe" if sys.platform == "win32" else "")
    required = [executable, "share/nxr-ui/quick-start/profile.xml"]
    if require_webview:
        required.append("bin/WebView2Loader.dll")
    errors = [f"Missing or empty {name}" for name in required if not files.get(name)]
    size = sum(files.values())
    if size > budget:
        errors.append(f"Payload exceeds budget by {size - budget} bytes")
    checks = []
    if files.get(executable):
        # Force the installed resource tree even if a development checkout is available.
        env = {**os.environ, "NXR_UI_SAMPLE_ROOT": str(stage / "share/nxr-ui")}
        with TemporaryDirectory(prefix="xos-quick-") as scratch:
            for mode, args in (("C++", []), ("XML", ["--xml"])):
                try:
                    result = subprocess.run([str(stage / executable), "--check", *args], cwd=scratch,
                                            env=env, timeout=30, capture_output=True, check=False)
                    checks.append({"mode": mode, "exit_code": result.returncode})
                    if result.returncode:
                        errors.append(f"{mode} check failed ({result.returncode}) " +
                                      result.stderr.decode(errors="replace"))
                except (OSError, subprocess.TimeoutExpired) as exc:
                    errors.append(f"{mode} check failed: {exc}")
    return {"host": platform.platform(), "stage": str(stage), "files": files, "payload_bytes": size,
            "budget_bytes": budget, "checks": checks, "errors": errors,
            "status": "failed" if errors else "passed"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage", type=Path, help="Directory installed by xmake install -o DIR ui_quick_start")
    parser.add_argument("--budget", type=int, default=10_000_000, help="Maximum uncompressed payload in bytes")
    parser.add_argument("--require-webview2", action="store_true", help="Require the Windows WebView2 loader")
    parser.add_argument("--report", type=Path, help="JSON result outside the install directory")
    args = parser.parse_args()
    stage = args.stage.resolve()
    if args.budget <= 0 or (args.require_webview2 and sys.platform != "win32"):
        parser.error("Provide a positive budget and use --require-webview2 only on Windows")
    if args.report and (stage in args.report.resolve().parents or stage == args.report.resolve()):
        parser.error("Keep the report outside the install directory")
    try:
        result = verify(stage, args.budget, args.require_webview2)
        data = json.dumps(result, indent=2)
        print(data)
        if args.report:
            args.report.write_text(data + "\n", encoding="utf-8")
        return int(bool(result["errors"]))
    except (ValueError, OSError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    raise SystemExit(main())
