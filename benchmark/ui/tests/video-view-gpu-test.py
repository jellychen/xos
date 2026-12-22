"""Run the same playback and seek checks on each native desktop display."""

import argparse
import re
import subprocess
import sys
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from threading import Thread


@contextmanager
def serve_clip(path: Path, enabled: bool):
    """Serve only this clip. Each request reads the requested byte range from disk."""
    if not enabled:
        yield None
        return
    size = path.stat().st_size

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self) -> None:
            span = re.fullmatch(r"bytes=(\d+)-(\d+)", self.headers.get("Range", ""))
            if self.path != "/clip.mp4" or not span:
                self.send_error(400)
                return
            first, end = map(int, span.groups())
            end = min(end, size - 1)
            if first > end:
                self.send_error(416)
                return
            self.send_response(206)
            self.send_header("Content-Length", str(end - first + 1))
            self.send_header("Content-Range", f"bytes {first}-{end}/{size}")
            self.send_header("Content-Type", "video/mp4")
            self.send_header("ETag", '"clip"')
            self.end_headers()
            with path.open("rb") as media:
                media.seek(first)
                try:
                    self.wfile.write(media.read(end - first + 1))
                # A new seek may cancel this range while Windows is still sending it.
                except (ConnectionAbortedError, ConnectionResetError, BrokenPipeError):
                    pass

        def log_message(self, _format: str, *_args: object) -> None:
            pass

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        worker = Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            yield f"http://127.0.0.1:{server.server_port}/clip.mp4"
        finally:
            server.shutdown()
            worker.join()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("player", type=Path, help="Built ui_video_demo executable")
    parser.add_argument("clips", type=Path, nargs="+", help="Local clips with moving pictures")
    parser.add_argument("--av-tests", type=Path, help="Also compare seeks to a linear AV decode")
    parser.add_argument("--all-sources", action="store_true",
                        help="Also repeat each case with in-memory input and loopback HTTP ranges")
    sharing = parser.add_mutually_exclusive_group()
    sharing.add_argument("--require-direct", action="store_true",
                         help="Require direct sampling even on Windows")
    sharing.add_argument("--allow-gpu-copy", action="store_true",
                        help="Allow GPU-only interop copies while still forbidding CPU staging")
    display = parser.add_mutually_exclusive_group()
    display.add_argument("--x11", action="store_true")
    display.add_argument("--wayland", action="store_true")
    display.add_argument("--win32", choices=("dx12", "angle", "vulkan", "angle-vulkan"),
                         help="Pin the Win32 GPU renderer for the GPU cases only")
    args = parser.parse_args()
    if args.win32 and sys.platform != "win32":
        parser.error("--win32 requires a Windows host")
    backend = ["--x11"] if args.x11 else ["--wayland"] if args.wayland else []
    allow_copy = args.allow_gpu_copy or (sys.platform == "win32" and not args.require_direct)
    strict = "--require-shared" if allow_copy else "--require-direct"
    cases = [
        ["--check", "--cpu"],
        ["--check", "--software", "--cpu"],
        ["--check", "--software"],
        ["--check", "--hardware", "--cpu"],
        ["--check", "--hardware"],
        ["--check"],
        [strict],
    ]
    if args.win32:
        for case in cases:
            if "--cpu" not in case:
                case.append("--" + args.win32)
    failures = []
    player = args.player.resolve(strict=True)
    for clip in args.clips:
        path = clip.resolve(strict=True)
        with serve_clip(path, args.all_sources) as url:
            commands = [[str(player), *backend, *case, str(path)] for case in cases]
            if url:
                commands.extend([str(player), *backend, *case, "--memory", str(path)] for case in cases)
                commands.extend([str(player), *backend, *case, url] for case in cases)
            if args.av_tests:
                commands.insert(0, [str(args.av_tests.resolve(strict=True)), "--check-seeks", str(path)])
            for command in commands:
                source = "HTTP" if command[-1] == url else "local"
                label = " ".join([clip.name, source, *command[1:-1]])
                print(label, flush=True)
                try:
                    subprocess.run(command, check=True, timeout=60)
                except (subprocess.SubprocessError, OSError) as error:
                    failures.append(label)
                    print(error, file=sys.stderr)
    if failures:
        print("Failed checks", *failures, sep="\n", file=sys.stderr)
        return 1
    print(f"Passed {len(args.clips)} clip(s) with {strict}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
