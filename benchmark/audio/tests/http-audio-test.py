"""Run Audio's Net regressions against deterministic, local HTTP fixtures."""

import argparse
import io
import re
import struct
import subprocess
import threading
import time
import wave
from collections import Counter
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def make_audio():
    """Make a four-second stereo WAV with a distinct signal on either side of a seek."""
    output = io.BytesIO()
    with wave.open(output, "wb") as wav:
        wav.setnchannels(2)
        wav.setsampwidth(2)
        wav.setframerate(48000)
        wav.writeframes(struct.pack("<hh", 16384, 16384) * 96000)
        wav.writeframes(struct.pack("<hh", -16384, -16384) * 96000)
    return output.getvalue()


def run(binary, smoke=None):
    """Host the fixture and verify that playback exercised the intended network behavior."""
    data = make_audio()
    tail_offset = len(data) - 16
    requests = Counter()
    lock = threading.Lock()
    range_held = threading.Event()
    audio_released = threading.Event()
    startup_released = threading.Event()
    seek_released = threading.Event()
    destroy_waiting = threading.Event()
    destroy_released = threading.Event()

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path == "/destroy-stall":
                destroy_waiting.set()
                destroy_released.wait(8)
                return
            if self.path == "/destroy-waiting":
                ready = b"yes" if destroy_waiting.is_set() else b"no"
                self.send_response(200)
                self.send_header("Content-Length", str(len(ready)))
                self.end_headers()
                self.wfile.write(ready)
                return
            if self.path.startswith("/seek-stall-waiting/"):
                required = int(self.path.rsplit("/", 1)[-1])
                with lock:
                    started = requests["/seek-stall", 128 * 1024] >= required
                ready = b"yes" if started else b"no"
                self.send_response(200)
                self.send_header("Content-Length", str(len(ready)))
                self.end_headers()
                self.wfile.write(ready)
                return
            if self.path == "/release-startup":
                startup_released.set()
                self.send_response(204)
                self.end_headers()
                return
            if self.path in ("/rebuffer-waiting", "/resume-rebuffer"):
                if self.path == "/resume-rebuffer":
                    audio_released.set()
                ready = b"yes" if range_held.is_set() else b"no"
                self.send_response(200)
                self.send_header("Content-Length", str(len(ready)))
                self.end_headers()
                self.wfile.write(ready)
                return
            if self.path == "/slow":
                with lock:
                    requests["slow"] += 1
                time.sleep(3)

            value = self.headers.get("Range", "")
            match = re.fullmatch(r"bytes=(\d+)-(\d+)", value)
            if self.path == "/whole":
                status, payload, extra = 200, data, {}
            elif match is None:
                self.send_error(400)
                return
            else:
                start, end = map(int, match.groups())
                end = min(end, len(data) - 1)
                if self.path == "/capped":
                    end = min(end, start + 32 * 1024 - 1)
                if self.path == "/retry-tail" and start < tail_offset:
                    end = min(end, tail_offset - 1)
                if start > end:
                    self.send_error(416)
                    return

                with lock:
                    requests[self.path, start] += 1
                    attempt = requests[self.path, start]
                if self.path == "/seek-stall" and start == 128 * 1024:
                    if not seek_released.wait(10):
                        self.send_error(504)
                        return
                if self.path == "/rebuffer" and start >= 512 * 1024:
                    range_held.set()
                    if not audio_released.wait(8):
                        self.send_error(504)
                        return
                if self.path == "/range-timeout" and start >= 512 * 1024 and attempt == 1:
                    time.sleep(0.8)
                if self.path == "/fast-start" and start > 0 and not startup_released.wait(8):
                    self.send_error(504)
                    return
                if self.path == "/retry-exhausted" or (
                    self.path == "/retry" and start > 0 and attempt == 1
                ):
                    status, payload, extra = 503, b"", {}
                elif self.path == "/retry-tail" and start == tail_offset and attempt == 1:
                    status, payload, extra = 503, b"The audio backend is temporarily unavailable.", {}
                elif self.path == "/range-becomes-whole" and start > 0:
                    status, payload, extra = 200, data, {}
                else:
                    status = 206
                    payload = data[start:end + 1]
                    unit = "Bytes" if self.path == "/capped" else "bytes"
                    extra = {
                        "Content-Range": f"{unit} {start}-{end}/{len(data)}",
                        "ETag": '"changed"' if self.path == "/revision" and start else '"stable"',
                    }

            self.send_response(status)
            self.send_header("Content-Length", str(len(payload)))
            for name, header in extra.items():
                self.send_header(name, header)
            self.end_headers()
            try:
                startup_bytes = 128 * 1024
                if self.path == "/fast-start" and start == 0 and len(payload) > startup_bytes:
                    self.wfile.write(payload[:startup_bytes])
                    self.wfile.flush()
                    if startup_released.wait(8):
                        self.wfile.write(payload[startup_bytes:])
                else:
                    self.wfile.write(payload)
            except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
                # Windows may report an aborted write when playback cancels a pending range.
                pass

        def log_message(self, *_):
            pass

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        worker = threading.Thread(target=server.serve_forever)
        worker.start()
        try:
            address = f"http://127.0.0.1:{server.server_port}"
            try:
                subprocess.run([binary, "--http", address], check=True, timeout=45)
                if smoke:
                    subprocess.run([smoke, "--url", address + "/range"], check=True, timeout=10)
            except (subprocess.CalledProcessError, subprocess.TimeoutExpired) as error:
                with lock:
                    raise RuntimeError(f"HTTP audio fixture requests: {dict(requests)}") from error
            with lock:
                assert requests["slow"] > 0, "The cancellation fixture was never requested"
                assert requests["/capped", 32 * 1024] > 0, "Short ranges did not advance the cursor"
                assert range_held.is_set() and audio_released.is_set(), "Playback never rebuffered"
                assert requests["/fast-start", 0] == 1 and startup_released.is_set(), (
                    "The startup fixture did not reach playback"
                )
                assert any(
                    isinstance(key, tuple) and key[0] == "/range-timeout"
                    and key[1] >= 512 * 1024 and count == 2
                    for key, count in requests.items()
                ), "The timed-out range was not retried"
                assert requests["/retry-exhausted", 0] == 3, "Failed playback exceeded its retry budget"
                assert requests["/retry-tail", tail_offset] == 2, "The short final range was not retried"
                assert requests["/seek-stall", 128 * 1024] >= 2, "The two obsolete reads were not tested"
                assert requests["/seek-stall", 0] == 1, "An interrupted seek downloaded the header again"
                assert any(
                    isinstance(key, tuple) and key[0] == "/range-becomes-whole" and key[1] > 0
                    for key in requests
                ), "Playback never exercised a server falling back midstream"
                assert any(
                    isinstance(key, tuple) and key[0] == "/retry" and key[1] > 0 and count > 1
                    for key, count in requests.items()
                ), "No noninitial range was retried"
        finally:
            audio_released.set()
            startup_released.set()
            seek_released.set()
            destroy_released.set()
            server.shutdown()
            worker.join()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", help="Path to the built audio_tests executable")
    parser.add_argument("--smoke", help="Path to the optional audio_playback_smoke executable")
    args = parser.parse_args()
    run(args.binary, args.smoke)
