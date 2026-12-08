"""Build and run the Net example or protocol checks from a source checkout."""

import argparse
import runpy
import shutil
import subprocess
import sys
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", nargs="?", default="demo", choices=("demo", "json", "check", "release"),
                        help="run a GET or JSON example, core protocols, or complete verification")
    parser.add_argument("--url", help="use this HTTP(S) URL or JSON service base URL")
    parser.add_argument("--native", action="store_true",
                        help="use URLSession on macOS for examples and HTTP checks")
    args = parser.parse_args()

    full = args.mode == "release"
    if args.native and sys.platform != "darwin":
        parser.error("--native requires macOS")
    if args.native and full:
        parser.error("release verifies all libcurl protocols; use check --native for URLSession HTTP")
    if args.url is not None and args.mode not in ("demo", "json"):
        parser.error("--url is only used by the examples")

    xmake = shutil.which("xmake")
    if not xmake:
        print("Install Xmake 3.0 or newer and put it on PATH", file=sys.stderr)
        return 2

    benchmark_dir = Path(__file__).resolve().parent
    root = benchmark_dir.parent.parent
    if args.mode in ("check", "release"):
        preflight = [sys.executable, str(benchmark_dir / "tests" / "release-verify.py"), "--preflight"]
        if not full:
            preflight.append("--core")
        result = subprocess.run(preflight, cwd=root)
        if result.returncode:
            return result.returncode

    runner = benchmark_dir.parent / "run-clean.py"
    config = ["-c", "-y", "--net_only=y",
              f"--net_full={'y' if full else 'n'}", "-m", "release"]
    if args.native:
        config.append("--net_native_downloads=y")
    if args.native and args.mode == "check":
        # The macOS-only pair uses one configuration and one copy of the Net library.
        command = ["sh", "-ec", '"$1" run net_http_api_test\n"$1" run net_download_test',
                   "net-check", xmake]
    else:
        target = {"demo": "net_quickstart", "json": "net_json_quickstart",
                  "check": "net_check", "release": "net_release_verify"}
        command = [xmake, "run", target[args.mode]]
        if args.url is not None:
            command.extend(["--", args.url])
    # Run in this process so an interrupt can finish the runner's cleanup.
    run_clean = runpy.run_path(str(runner))["main"]
    return run_clean([*config, "--", *command], {"NET_TEST_PYTHON": sys.executable})


if __name__ == "__main__":
    try:
        sys.exit(main())
    except OSError as error:
        print(f"Net startup could not complete ({error})", file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        sys.exit(130)
