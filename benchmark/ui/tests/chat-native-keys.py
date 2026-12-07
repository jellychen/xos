"""Run the chat keyboard benchmark in a fresh X11 display or nested Weston session."""

from __future__ import annotations

from contextlib import contextmanager
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import time


@contextmanager
def child(command, **options):
    """Reap each compositor and client, including when one of the keyboard checks fails."""
    with subprocess.Popen(command, **options) as process:
        try:
            yield process
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    process.kill()


def await_ready(process, ready):
    """Report when the private desktop publishes the resource the test is awaiting."""
    deadline = time.monotonic() + 5
    while process.poll() is None and time.monotonic() < deadline:
        if ready():
            return
        time.sleep(0.025)
    raise RuntimeError("Private desktop service did not become ready.")


def run_chat(binary, backend, options):
    """Submit one real desktop key per request and stream the benchmark's results."""
    with child(["timeout", "45s", binary, "--benchmark-native-input", backend, *options],
               stdout=subprocess.PIPE, text=True) as client:
        for line in client.stdout:
            if line.startswith("chat-keyboard: "):
                key = line.split()[-1]
                if key not in ("a", "BackSpace"):
                    raise RuntimeError("Unexpected key requested by chat benchmark.")
                subprocess.run(["xdotool", "key", "--delay", "0", key], check=True, timeout=3)
            else:
                print(line, end="", flush=True)
        return client.wait()


def run_in_private_display(binary, backend, options):
    """Select an isolated native stack with a working window manager and US keyboard."""
    os.environ.update(LC_ALL="C.UTF-8", XMODIFIERS="@im=none", XKB_DEFAULT_LAYOUT="us")
    subprocess.run(["setxkbmap", "-layout", "us"], check=True, timeout=3)
    with TemporaryDirectory(prefix="nxr-chat-keys-", dir="/tmp") as scratch:
        if backend == "x11":
            command = ["openbox", "--sm-disable"]
        else:
            os.environ.update(XDG_RUNTIME_DIR=scratch, WAYLAND_DISPLAY="nxr-keyboard")
            command = [
                "weston", "--no-config", "--backend=x11", "--renderer=pixman",
                "--shell=desktop", "--idle-time=0", "--width=1600", "--height=1000",
                "--socket=nxr-keyboard", "--log=" + scratch + "/weston.log",
            ]
        with open(Path(scratch) / "session.log", "w+") as log:
            with child(command, stdout=log, stderr=subprocess.STDOUT) as desktop:
                if backend == "x11":
                    def window_manager_ready():
                        status = subprocess.run(
                            ["xprop", "-root", "_NET_SUPPORTING_WM_CHECK"],
                            capture_output=True, timeout=3)
                        return b"window id" in status.stdout

                    await_ready(desktop, window_manager_ready)
                else:
                    def compositor_ready():
                        return (Path(scratch) / "nxr-keyboard").is_socket()

                    await_ready(desktop, compositor_ready)
                    weston = subprocess.check_output(
                        ["xdotool", "search", "--sync", "--onlyvisible", "--class", "weston"],
                        text=True, timeout=5).splitlines()[0]
                    subprocess.run(["xdotool", "windowfocus", "--sync", weston],
                                   check=True, timeout=3)
                result = run_chat(binary, backend, options)
            if result:
                log.seek(0)
                print(log.read(), file=sys.stderr)
            return result


def main(arguments):
    """Always start a separate X server before sending any keyboard events."""
    private = arguments[:1] == ["--private-display"]
    if private:
        arguments = arguments[1:]
    options = arguments[2:]
    if len(arguments) < 2 or arguments[1] not in ("x11", "wayland") or options not in (
        [], ["--verify-performance"]
    ):
        print("Usage: chat-native-keys.py UI_CHAT_DEMO x11|wayland [--verify-performance]",
              file=sys.stderr)
        return 2
    binary = str(Path(arguments[0]).resolve(strict=True))
    if private:
        return run_in_private_display(binary, arguments[1], options)
    os.execvp(
        "xvfb-run", ["xvfb-run", "-a", "-s", "-noreset -screen 0 1900x1200x24 -nolisten tcp",
                     sys.executable, str(Path(__file__).resolve()), "--private-display",
                     binary, arguments[1], *options])


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
