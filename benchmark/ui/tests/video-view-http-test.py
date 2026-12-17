"""Exercise the VideoView against a bounded loopback HTTP range server."""

import argparse
import re
import subprocess
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Lock, Thread
from time import sleep


def run(binary: str, sound: bool, weak: bool, seek_clip: Path | None) -> None:
    """Serve a generated MP4 in small range windows and verify playback controls."""
    with TemporaryDirectory(prefix="video-view-http-") as temp:
        path = Path(temp) / "video.mp4"
        fixture = "--make-sound-fixture" if sound else "--make-fixture"
        subprocess.run([binary, fixture, str(path)], check=True, timeout=15)
        media = path.read_bytes()
        offsets: set[int] = set()
        attempts: dict[int, int] = {}
        attempts_lock = Lock()
        marker = Path(temp) / "seek-ready"
        delayed: set[str] = set()

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self) -> None:
                if seek_clip and self.path in ("/recover.mp4", "/failure.mp4", "/cancel.mp4"):
                    match = re.fullmatch(r"bytes=(\d+)-(\d+)", self.headers.get("Range", ""))
                    if not match:
                        self.send_error(400)
                        return
                    start, end = map(int, match.groups())
                    size = seek_clip.stat().st_size
                    end = min(size - 1, end)
                    wait = False
                    with attempts_lock:
                        if marker.exists() and self.path not in delayed:
                            delayed.add(self.path)
                            wait = True
                    if wait:
                        sleep(1.6 if self.path == "/cancel.mp4" else 0.25)
                        if self.path == "/failure.mp4":
                            self.send_error(404)
                            return
                    try:
                        self.send_response(206)
                        self.send_header("Content-Length", str(end - start + 1))
                        self.send_header("Content-Range", f"bytes {start}-{end}/{size}")
                        self.send_header("ETag", '"seek"')
                        self.end_headers()
                        with seek_clip.open("rb") as clip:
                            clip.seek(start)
                            self.wfile.write(clip.read(end - start + 1))
                    except (BrokenPipeError, ConnectionResetError):
                        pass
                    return
                if self.path in ("/slow.mp4", "/slow-error.mp4"):
                    sleep(0.24)
                    if self.path == "/slow-error.mp4":
                        self.close_connection = True
                        try:
                            self.send_error(404)
                        except (BrokenPipeError, ConnectionResetError):
                            pass
                        return
                    self.send_response(200)
                    self.send_header("Content-Length", str(len(media)))
                    self.end_headers()
                    try:
                        self.wfile.write(media)
                    except (BrokenPipeError, ConnectionResetError):
                        pass
                    return
                if self.path == "/timeout.mp4":
                    sleep(0.3)
                    self.close_connection = True
                    return
                if self.path not in ("/video.mp4", "/bad-range.mp4"):
                    self.send_error(404)
                    return
                match = re.fullmatch(r"bytes=(\d+)-(\d+)", self.headers.get("Range", ""))
                if not match:
                    self.send_error(400)
                    return
                start, end = map(int, match.groups())
                end = min(end, len(media) - 1, start + 511)
                if start > end:
                    self.send_error(416)
                    return
                with attempts_lock:
                    attempts[start] = attempts.get(start, 0) + 1
                    first = attempts[start] == 1
                if weak and first and start == 0:
                    self.send_error(503)
                    return
                if weak:
                    sleep(0.018)
                self.send_response(206)
                self.send_header("Content-Length", str(end - start + 1))
                response_start = start + 1 if self.path == "/bad-range.mp4" else start
                self.send_header("Content-Range", f"bytes {response_start}-{end}/{len(media)}")
                self.send_header("Content-Type", "video/mp4")
                self.send_header("ETag", '"video-view-fixture"')
                self.end_headers()
                if weak and first and start == 512:
                    self.wfile.write(media[start : start + 8])
                    self.close_connection = True
                    return
                offsets.add(start)
                self.wfile.write(media[start : end + 1])

            def log_message(self, _format: str, *_args: object) -> None:
                pass

        with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
            worker = Thread(target=server.serve_forever, daemon=True)
            worker.start()
            try:
                url = f"http://127.0.0.1:{server.server_port}/video.mp4"
                subprocess.run([binary, "--url", url], check=True, timeout=25)
                subprocess.run(
                    [binary, "--url-slow", f"http://127.0.0.1:{server.server_port}/slow.mp4"],
                    check=True,
                    timeout=15,
                )
                for filename in ("missing.mp4", "bad-range.mp4", "timeout.mp4", "slow-error.mp4"):
                    subprocess.run(
                        [binary, "--url-error", f"http://127.0.0.1:{server.server_port}/{filename}"],
                        check=True,
                        timeout=15,
                    )
                if seek_clip:
                    for name in ("recover", "failure", "cancel"):
                        marker.unlink(missing_ok=True)
                        address = f"http://127.0.0.1:{server.server_port}/{name}.mp4"
                        subprocess.run(
                            [binary, "--url-seek", address, str(marker)], check=True, timeout=20
                        )
                    print("Remote seek recovery, failure and cancellation passed")
            finally:
                server.shutdown()
                worker.join()
        if len(offsets) < 2:
            raise RuntimeError("VideoView did not fetch the MP4 through multiple byte ranges")
        if weak and (attempts.get(0, 0) < 2 or attempts.get(512, 0) < 2):
            raise RuntimeError("VideoView did not retry both weak-network failures")
        print(f"VideoView HTTP playback passed across {len(offsets)} range positions")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", help="Path to ui_video_tests")
    parser.add_argument("--sound", action="store_true", help="Include an audio track")
    parser.add_argument("--weak", action="store_true", help="Inject delays and transient failures")
    parser.add_argument("--seek-clip", type=Path, help="An indexed MP4 with uncached later ranges")
    args = parser.parse_args()
    run(args.binary, args.sound, args.weak, args.seek_clip)
