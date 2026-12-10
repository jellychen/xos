"""Exercise the VideoView against a bounded loopback HTTP range server."""

from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory
from threading import Lock, Thread
from time import sleep


def run(binary: str, sound: bool, weak: bool) -> None:
    """Serve a generated MP4 in small range windows and verify playback controls."""
    with TemporaryDirectory(prefix="video-view-http-") as temp:
        path = Path(temp) / "video.mp4"
        fixture = "--make-sound-fixture" if sound else "--make-fixture"
        subprocess.run([binary, fixture, str(path)], check=True, timeout=15)
        media = path.read_bytes()
        offsets: set[int] = set()
        attempts: dict[int, int] = {}
        attempts_lock = Lock()

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self) -> None:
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
                for filename in ("missing.mp4", "bad-range.mp4", "timeout.mp4"):
                    subprocess.run(
                        [binary, "--url-error", f"http://127.0.0.1:{server.server_port}/{filename}"],
                        check=True,
                        timeout=15,
                    )
            finally:
                server.shutdown()
                worker.join()
        if len(offsets) < 2:
            raise RuntimeError("VideoView did not fetch the MP4 through multiple byte ranges")
        if weak and (attempts.get(0, 0) < 2 or attempts.get(512, 0) < 2):
            raise RuntimeError("VideoView did not retry both weak-network failures")
        print(f"VideoView HTTP playback passed across {len(offsets)} range positions")


if __name__ == "__main__":
    run(sys.argv[1], "--sound" in sys.argv[2:], "--weak" in sys.argv[2:])
