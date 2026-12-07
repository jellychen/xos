"""Configure and run a benchmark using a disposable xmake build and config directory."""

from __future__ import annotations

import os
from pathlib import Path
import signal
import subprocess
import sys
from tempfile import TemporaryDirectory
from typing import BinaryIO


def run_child(
    command: list[str],
    project: Path,
    environment: dict[str, str],
    output: BinaryIO | None = None,
) -> int:
    """Stop the test process group before removing its working data on interruption."""
    grouped = os.name == "posix"
    creation_flags = subprocess.CREATE_NEW_PROCESS_GROUP if os.name == "nt" else 0
    with subprocess.Popen(
        command,
        cwd=project,
        env=environment,
        stdout=output,
        stderr=subprocess.STDOUT if output is not None else None,
        start_new_session=grouped,
        creationflags=creation_flags,
    ) as child:
        try:
            return child.wait()
        finally:
            if grouped:
                # A command can exit while a compiler or test helper is still running.
                try:
                    os.killpg(child.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
            elif child.returncode is None:
                # Stop the compiler subprocesses that can still hold files open.
                try:
                    subprocess.run(
                        ["taskkill", "/pid", str(child.pid), "/t", "/f"],
                        check=False,
                        stdout=subprocess.DEVNULL,
                        stderr=subprocess.DEVNULL,
                    )
                except OSError:
                    pass
                if child.poll() is None:
                    child.kill()


def terminate(signum: int, _frame: object) -> None:
    """End the run through its cleanup path on SIGTERM."""
    raise SystemExit(128 + signum)


def main(
    arguments: list[str],
    extra_environment: dict[str, str] | None = None,
    *,
    output: BinaryIO | None = None,
    temporary_parent: str | None = None,
) -> int:
    """Run xmake test by default, or a custom command supplied after a double dash."""
    if arguments in (["-h"], ["--help"]):
        print("Usage: python3 benchmark/run-clean.py [xmake config options] [-- command ...]")
        return 0
    split = arguments.index("--") if "--" in arguments else len(arguments)
    configure = arguments[:split]
    command = arguments[split + 1 :] or ["xmake", "test"]
    project = Path(__file__).resolve().parents[1]
    workspace = TemporaryDirectory(prefix="nxr-benchmark-", dir=temporary_parent)
    scratch = Path(workspace.name)
    previous_terminate = signal.signal(signal.SIGTERM, terminate)
    try:
        temporary = scratch / "tmp"
        temporary.mkdir()
        environment = {
            **os.environ,
            **(extra_environment or {}),
            "XMAKE_CONFIGDIR": str(scratch / "config"),
            "XMAKE_PKG_CACHEDIR": str(scratch / "package-builds"),
            "XMAKE_TMPDIR": str(temporary),
            "XMAKE_STATS": "false",
            "NXR_TEST_RUN_DIR": str(scratch),
            # Clang can otherwise put precompiled modules in the user's cache.
            "CLANG_MODULE_CACHE_PATH": str(scratch / "clang-modules"),
            "PYTHONPYCACHEPREFIX": str(scratch / "python-cache"),
            "TMPDIR": str(temporary),
            "TEMP": str(temporary),
            "TMP": str(temporary),
        }
        status = run_child(
            ["xmake", "f", *configure, "--ccache=n", "--builddir=" + str(scratch / "build")],
            project,
            environment,
            output,
        )
        if status == 0:
            status = run_child(command, project, environment, output)
        return status if status >= 0 else 128 - status
    except KeyboardInterrupt:
        return 130
    finally:
        try:
            workspace.cleanup()
            if output is None:
                print("Removed temporary test build.", flush=True)
        finally:
            signal.signal(signal.SIGTERM, previous_terminate)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
