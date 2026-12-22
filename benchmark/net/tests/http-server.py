"""Run the HTTP and WebSocket integration executable against a loopback fixture."""

import argparse
import base64
import gzip
import hashlib
import os
import re
import shlex
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
from contextlib import ExitStack, contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

sys.dont_write_bytecode = True
from tls_fixture import tls_context

CALLBACK_BLOCK_BODY = b"x" * (12 * 1024 * 1024)
CALLBACK_PRESSURE_BODY = b"x" * (16 * 1024 * 1024)
WS_CALLBACK_BODY = b"x" * (8 * 1024 * 1024)
HELD_RESPONSE_BODY = b"x" * (18 * 1024 * 1024)
DOWNLOAD_BINARY = b"\x00net\xff\r\n"
WS_MASK_TABLES = tuple(bytes(byte ^ key for byte in range(256)) for key in range(256))


def read_frame(stream, header=None):
    first, second = stream.read(2) if header is None else header
    size = second & 127
    if size == 126:
        size = struct.unpack("!H", stream.read(2))[0]
    elif size == 127:
        size = struct.unpack("!Q", stream.read(8))[0]
    assert second & 128, "client frames must be masked"
    mask = stream.read(4)
    raw = stream.read(size)
    if len(mask) != 4 or len(raw) != size:
        raise ValueError("incomplete client frame")
    # Decode in C so large test frames do not spend the Pong deadline in the fixture.
    data = bytearray(raw)
    for lane, key in enumerate(mask):
        data[lane::4] = raw[lane::4].translate(WS_MASK_TABLES[key])
    return first & 15, first & 128, bytes(data)


def frame(opcode, payload, final=True):
    first = opcode | (128 if final else 0)
    size = len(payload)
    if size <= 125:
        return bytes((first, size)) + payload
    if size <= 65535:
        return struct.pack("!BBH", first, 126, size) + payload
    return struct.pack("!BBQ", first, 127, size) + payload


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    parallel = threading.Event()

    def log_message(self, *_args):
        pass

    def handle(self):
        try:
            super().handle()
        except (ConnectionError, ssl.SSLEOFError):
            # Cancellation can close a loopback TLS connection mid-response.
            pass

    def respond(self, status, body=b"", headers=()):
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        if self.command != "HEAD":
            try:
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass

    def reset_connection(self):
        self.close_connection = True
        linger = struct.pack("hh" if os.name == "nt" else "ii", 1, 0)
        self.connection.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, linger)
        self.connection.close()

    def interrupted_response(self, path):
        complete = b"slow but complete"
        self.send_response(200)
        self.send_header("Content-Length", str(len(complete)))
        self.end_headers()
        self.wfile.write(complete[:5])
        if path.endswith("/fault-stall"):
            time.sleep(1)
        elif path.endswith("/fault-reset"):
            time.sleep(0.07)
            self.reset_connection()
        else:
            time.sleep(0.06)
            self.wfile.write(complete[5:9])
            time.sleep(0.06)
            self.wfile.write(complete[9:])

    def held_response(self, path):
        self.connection.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 64 * 1024)
        self.send_response(200)
        self.send_header("Content-Length", str(len(HELD_RESPONSE_BODY) + 1))
        self.end_headers()
        self.wfile.write(HELD_RESPONSE_BODY)
        with self.server.receive_condition:
            self.server.active_receives += 1
            self.server.receive_condition.notify_all()
        if self.server.receive_released.wait(7):
            if path.endswith("/receive-hold-reset"):
                self.reset_connection()
            else:
                self.wfile.write(b"!")

    def wait_for_cancellation(self, track=True, body=b"ready"):
        self.send_response(200)
        self.send_header("Content-Length", str(len(body) + 1))
        self.end_headers()
        self.wfile.write(body)
        if track:
            with self.server.cancel_condition:
                self.server.cancel_started += 1
                self.server.cancel_condition.notify_all()
        self.close_connection = True
        self.connection.settimeout(6 if track else 25)
        try:
            if self.rfile.read(1):
                return
        except TimeoutError:
            return
        except ConnectionError:
            pass
        if track:
            with self.server.cancel_condition:
                self.server.cancel_closed += 1
                self.server.cancel_condition.notify_all()

    def do_GET(self):
        path = self.path.split("?")[0]
        if path.startswith("/ws"):
            self.websocket(path)
        elif path.endswith("/method-echo"):
            self.respond(200, headers=(("X-Method", self.command),))
        elif "/method-redirect/" in path:
            self.method_redirect(path)
        elif path.endswith("/inspect"):
            self.respond(200, self.path.encode(), (
                ("X-Default", self.headers.get("X-Default", "")),
                ("X-Repeat", "one"), ("X-Repeat", "two"),
            ))
        elif path.endswith("/cookies"):
            self.respond(200, self.headers.get("Cookie", "").encode())
        elif path.endswith("/late-cookie"):
            time.sleep(0.12)
            self.respond(200, headers=(("Set-Cookie", "session=late; Path=/api/private"),))
        elif path.endswith("/delete-cookie"):
            self.respond(200, headers=(("Set-Cookie", "session=gone; Max-Age=0; Path=/api/private"),))
        elif path.endswith("/compressed"):
            self.respond(200, gzip.compress(b"compressed response"), (("Content-Encoding", "gzip"),))
        elif path.endswith("/compressed-large"):
            self.respond(200, gzip.compress(b"x" * 4096), (("Content-Encoding", "gzip"),))
        elif path.endswith("/download-binary"):
            self.respond(200, DOWNLOAD_BINARY)
        elif path.endswith(("/download-pattern-a", "/download-pattern-b")):
            self.respond(200, path[-1:].encode() * (256 * 1024))
        elif path.endswith("/download-redirect"):
            self.respond(302, b"intermediate", (("Location", "./download-binary"),))
        elif path.endswith("/download-partial"):
            self.respond(206, b"broken", (("Content-Range", "bytes 0-5/30"),))
        elif path.endswith("/download-empty"):
            self.respond(204)
        elif path.endswith("/download-large"):
            block = b"\xa5" * (64 * 1024)
            blocks = 129 * 16
            self.send_response(200)
            self.send_header("Content-Length", str(blocks * len(block)))
            self.end_headers()
            for _ in range(blocks):
                self.wfile.write(block)
        elif path.endswith("/callback-block-large"):
            self.respond(200, CALLBACK_BLOCK_BODY * 4)
        elif path.endswith("/callback-block"):
            self.respond(200, CALLBACK_BLOCK_BODY)
        elif path.endswith("/callback-pressure"):
            self.respond(200, CALLBACK_PRESSURE_BODY)
        elif path.endswith("/callback-pressure-error"):
            self.respond(404, CALLBACK_PRESSURE_BODY)
        elif path.endswith("/callback-owner-gate"):
            self.respond(404 if self.server.callback_owner_released.wait(4) else 503)
        elif path.endswith("/callback-owner-release"):
            self.server.callback_owner_released.set()
            self.respond(200)
        elif path.endswith("/cross-close-ready"):
            self.respond(200 if self.server.cross_close_started.wait(4) else 503)
        elif path.endswith("/cross-close-release"):
            self.server.cross_close_released.set()
            self.respond(200)
        elif path.endswith("/cross-close-echoed"):
            self.respond(200 if self.server.cross_close_echoed.wait(4) else 503)
        elif path == "/api/write-fault-release":
            self.server.write_fault_release.set()
            self.respond(200)
        elif path.endswith("/ping-close-ready"):
            self.respond(200 if self.server.ping_close_started.wait(2) else 503)
        elif path.endswith("/sync-upgrade-started"):
            self.respond(200 if self.server.sync_upgrade_started.wait(2) else 503)
        elif path.endswith("/sync-upgrade-closed"):
            self.respond(200 if self.server.sync_upgrade_closed.wait(2) else 503)
        elif path.endswith("/cancel-hold"):
            self.wait_for_cancellation()
        elif path.endswith("/admission-hold"):
            self.wait_for_cancellation(track=False)
        elif path.endswith("/download-hold"):
            self.wait_for_cancellation(track=False, body=b"p" * (64 * 1024))
        elif path.endswith(("/cancel-started", "/cancel-closed")):
            counter = "cancel_started" if path.endswith("/cancel-started") else "cancel_closed"
            expected = int(self.headers["X-Test-Count"])
            with self.server.cancel_condition:
                reached = self.server.cancel_condition.wait_for(
                    lambda: getattr(self.server, counter) >= expected, timeout=4)
                count = getattr(self.server, counter)
            self.respond(200 if reached else 503, str(count).encode())
        elif path.endswith(("/receive-hold", "/receive-hold-reset")):
            self.held_response(path)
        elif path.endswith("/receive-ready"):
            with self.server.receive_condition:
                ready = self.server.receive_condition.wait_for(
                    lambda: self.server.active_receives == 7, timeout=4)
            self.respond(200 if ready else 503)
        elif path.endswith("/receive-release"):
            self.server.receive_released.set()
            self.respond(200)
        elif path.endswith("/oversized-header"):
            self.respond(200, headers=(("X-Oversize", "x" * 512),))
        elif path.endswith("/redirect-to"):
            self.respond(302, headers=(("Location", self.headers["X-Redirect-Target"]),))
        elif path.endswith("/download-relay"):
            self.respond(302, headers=(("Location", self.path.partition("?")[2]),))
        elif path.endswith("/redirect-with-body"):
            body = b"intermediate"
            self.send_response(302)
            self.send_header("Location", "./inspect?key=a%20b")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            time.sleep(0.8)
            self.wfile.write(body)
        elif path.endswith("/queue-blocker"):
            self.server.queue_started.set()
            self.respond(200 if self.server.queue_released.wait(3) else 503)
        elif path.endswith("/queue-ready"):
            self.respond(200 if self.server.queue_started.wait(2) else 503)
        elif path.endswith("/queue-release"):
            self.server.queue_released.set()
            self.respond(200)
        elif path.endswith("/upload-budget-release"):
            self.server.upload_budget_released.set()
            self.respond(200)
        elif path.endswith(("/fault-slow", "/fault-stall", "/fault-reset")):
            self.interrupted_response(path)
        elif path.endswith("/fault-chunk"):
            self.send_response(200)
            self.send_header("Transfer-Encoding", "chunked")
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(b"5\r\nhello\r\n6\r\ncut")
            self.close_connection = True
        elif path.endswith("/parallel-first"):
            self.respond(200 if self.parallel.wait(2) else 503)
        elif path.endswith("/parallel-second"):
            self.parallel.set()
            self.respond(200)
        elif path.endswith("/ping-blocked"):
            self.server.ping_started.set()
            self.server.ping_released.wait(3)
            self.respond(200)
        elif path.endswith("/ping-ready"):
            self.respond(200 if self.server.ping_started.wait(2) else 503)
        elif path.endswith("/ping-release"):
            self.server.ping_released.set()
            self.respond(200)
        elif path.endswith("/slow"):
            time.sleep(0.75)
            self.respond(200)
        else:
            self.respond(404, b"missing")

    do_HEAD = do_GET

    def method_redirect(self, path):
        status = int(path.rsplit("/", 1)[-1])
        self.respond(status, headers=(("Location", "/api/method-echo"),))

    def dns_response(self, body):
        question = body[12:]
        if (self.headers.get("Content-Type") != "application/dns-message"
                or self.headers.get("Accept") != "application/dns-message"
                or len(question) != 18
                or body[:12] != bytes.fromhex("000001000001000000000000")
                or question[:-4].lower() != b"\x07example\x04test\x00"):
            self.respond(400)
            return
        headers = (("Content-Type", "application/dns-message"), ("Age", "30"))
        if self.path.endswith("/dns-missing"):
            self.respond(200, struct.pack("!6H", 0, 0x8183, 1, 0, 0, 0) + question, headers)
            return
        if self.path.endswith("/dns-stalled"):
            time.sleep(0.4)

        record_type, _ = struct.unpack("!HH", question[-4:])
        target = b"\x05alias\xc0\x14"
        values = {
            1: bytes((192, 0, 2, 7)), 2: target, 5: target, 12: target,
            15: b"\x00\x0a" + target, 16: b"\x03foo\x03bar",
            28: bytes.fromhex("20010db8000000000000000000000007"),
            33: struct.pack("!3H", 1, 5, 443) + target,
        }
        value = values[record_type]
        path = self.path
        if path.endswith("/dns-mismatched"):
            question = b"\x07another" + question[8:]
        elif path.endswith("/dns-media"):
            headers = (("Content-Type", "text/plain"),)
        flags = 0x8380 if path.endswith("/dns-truncated") else 0x8180
        reply = struct.pack("!6H", 0, flags, 1, 1, 0, 0) + question
        pointer = 12 if not self.path.endswith("/dns-invalid") else len(reply)
        reply += struct.pack("!HHHIH", 0xc000 | pointer, record_type, 1, 120, len(value)) + value
        self.respond(200, reply, headers)

    def do_POST(self):
        if self.path.endswith("/upload-budget-hold"):
            self.close_connection = True
            self.server.upload_budget_released.wait(7)
        elif self.path.endswith("/login"):
            self.respond(302, headers=(
                ("Location", "/api/private/cookies"), ("X-Intermediate", "redirect"),
                ("Set-Cookie", "session=one; HttpOnly; Path=/api/private"),
            ))
        else:
            body = self.rfile.read(int(self.headers.get("Content-Length", "0")))
            if self.path.startswith("/dns-"):
                self.dns_response(body)
            elif "/method-redirect/" in self.path:
                self.method_redirect(self.path)
            elif self.path.endswith("/created"):
                self.respond(201, body, (("Location", "/api/inspect"),))
            elif self.path.endswith("/redirect-upload"):
                self.respond(307, headers=(("Location", self.headers["X-Redirect-Target"]),))
            else:
                self.respond(200, body, (
                    ("X-Type", self.headers.get("Content-Type", "")), ("X-Method", self.command),
                ))

    do_PATCH = do_POST
    do_PUT = do_POST
    do_DELETE = do_POST
    do_OPTIONS = do_POST

    def websocket(self, path):
        self.close_connection = True
        if path == "/ws-handshake-timeout":
            time.sleep(1.5)
            return
        if self.headers.get("X-Test") != "websocket":
            self.respond(403)
            return
        if path == "/ws-sync-upgrade-stall":
            self.server.sync_upgrade_started.set()
            self.connection.settimeout(5)
            try:
                if self.rfile.read(1):
                    return
            except TimeoutError:
                return
            except ConnectionError:
                pass
            self.server.sync_upgrade_closed.set()
            return
        key = self.headers["Sec-WebSocket-Key"]
        accept = base64.b64encode(hashlib.sha1(
            (key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode("ascii")
        ).digest()).decode("ascii")
        self.send_response(101)
        self.send_header("Upgrade", "websocket")
        self.send_header("Connection", "Upgrade")
        self.send_header("Sec-WebSocket-Accept", accept)
        self.end_headers()
        self.connection.settimeout(5)
        if path == "/ws-crossed-close":
            assert read_frame(self.rfile) == (9, 128, b"first")
            self.server.cross_close_started.set()
            if self.server.cross_close_released.wait(4):
                payload = b"\x03\xe8peer close"
                self.wfile.write(frame(8, payload))
                if read_frame(self.rfile) == (8, 128, payload):
                    self.server.cross_close_echoed.set()
            return
        if path == "/ws-ping-close-under-backpressure":
            self.connection.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
            assert read_frame(self.rfile) == (9, 128, b"closing")
            self.server.ping_close_started.set()
            first, second = self.rfile.read(2)
            assert first & 15 == 2 and second & 127 == 127
            # Leave the binary frame unread, even after sending Close.
            self.wfile.write(frame(8, b"\x03\xe8"))
            time.sleep(2)
            return
        if path in ("/ws-fault-write", "/ws-disconnect-write"):
            self.connection.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
            self.connection.settimeout(5)
            try:
                first, second = self.rfile.read(2)
                assert first & 15 == 2 and second & 127 == 127
                if path == "/ws-disconnect-write":
                    self.wfile.write(frame(1, b"write blocked"))
                    # Keep the receive window closed until the client disconnects its writer.
                    time.sleep(5)
                else:
                    self.wfile.write(frame(1, b"before write drop"))
                    if self.server.write_fault_release.wait(5):
                        self.reset_connection()
            except (ValueError, ConnectionError, TimeoutError):
                pass
            return
        if path in ("/ws-fault-reset", "/ws-fault-eof"):
            try:
                opcode, _, _ = read_frame(self.rfile)
                assert opcode == 9, "the fault must interrupt a ping waiting for pong"
                self.wfile.write(frame(1, b"before drop") + frame(1, b"incomplete", False))
                time.sleep(0.3)
                if path == "/ws-fault-reset":
                    self.reset_connection()
            except (ValueError, ConnectionError, TimeoutError):
                pass
            return
        if path in ("/ws-send-timeout", "/ws-duplex-backpressure"):
            self.connection.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
            if path == "/ws-duplex-backpressure":
                time.sleep(0.12)
                self.wfile.write(frame(1, b"notification during blocked send"))
            time.sleep(1.5)
            return
        if path == "/ws-ping-during-write":
            header = self.rfile.read(2)
            if len(header) != 2:
                return
            ping = frame(9, b"during a pending write")
            self.wfile.write(ping[:7])
            time.sleep(0.10)
            self.wfile.write(ping[7:])
            opcode, final, body = read_frame(self.rfile, header)
            good = opcode == 2 and final and len(body) == 8 * 1024 * 1024 and body.count(b"x") == len(body)
            pong = read_frame(self.rfile)
            self.wfile.write(frame(1, b"pong verified" if good and pong == (10, 128, ping[2:])
                                   else b"outgoing frame changed"))
        try:
            while True:
                opcode, final, data = read_frame(self.rfile)
                if not final:
                    raise AssertionError("test sends one frame per message")
                if path == "/ws-silent":
                    continue
                if opcode == 8:
                    self.wfile.write(frame(8, data))
                    return
                if path in ("/ws-callback-pressure", "/ws-receive-pressure"):
                    if opcode == 9:
                        self.wfile.write(frame(10, data))
                    elif data == b"large":
                        self.wfile.write(frame(2, WS_CALLBACK_BODY, path == "/ws-callback-pressure"))
                    elif opcode != 10:
                        self.wfile.write(frame(opcode, data))
                    continue
                if opcode == 9:
                    self.wfile.write(frame(1, b"during ping"))
                    if path == "/ws-ping-late":
                        time.sleep(0.4)
                    self.wfile.write(frame(10, data))
                elif data == b"fragment":
                    self.wfile.write(frame(1, b"frag", False) + frame(9, b"server") +
                                     frame(0, b"mented"))
                elif data == b"split-ping":
                    payload = b"prefix\x00" + b"x" * 118
                    ping = frame(9, payload)
                    self.wfile.write(ping[:25])
                    time.sleep(0.15)
                    self.wfile.write(ping[25:])
                    pong = read_frame(self.rfile)
                    self.wfile.write(frame(9, b""))
                    empty_pong = read_frame(self.rfile)
                    good = pong == (10, 128, payload) and empty_pong == (10, 128, b"")
                    self.wfile.write(frame(1, b"pong verified" if good else b"pong payload changed"))
                elif data == b"slow-fragment":
                    self.wfile.write(frame(1, b"slow ", False))
                    time.sleep(0.15)
                    self.wfile.write(frame(0, b"message"))
                elif data == b"steady-fragments":
                    self.wfile.write(frame(1, b"", False))
                    for index in range(10):
                        time.sleep(0.04)
                        self.wfile.write(frame(0, b"x", index == 9))
                elif data == b"idle-fragment":
                    self.wfile.write(frame(1, b"first", False))
                elif data == b"invalid-text":
                    self.wfile.write(frame(1, b"\xe2", False) + frame(0, b"x"))
                elif data == b"invalid-close":
                    self.wfile.write(frame(8, b"\x03\xee"))
                elif data == b"peer-close":
                    self.wfile.write(frame(8, b"\x03\xe8peer"))
                    assert read_frame(self.rfile)[0] == 8
                    return
                elif opcode != 10:
                    self.wfile.write(frame(opcode, data))
        except (ValueError, ConnectionError, TimeoutError):
            return


class LoopbackServer(ThreadingHTTPServer):
    # Seven held responses and a probe can connect before the first accept on Windows.
    request_queue_size = max(32, ThreadingHTTPServer.request_queue_size)


@contextmanager
def run_server(tls=None):
    with LoopbackServer(("127.0.0.1", 0), Handler) as server:
        server.upload_budget_released = threading.Event()
        server.queue_started = threading.Event()
        server.queue_released = threading.Event()
        server.callback_owner_released = threading.Event()
        server.cross_close_started = threading.Event()
        server.cross_close_released = threading.Event()
        server.cross_close_echoed = threading.Event()
        server.write_fault_release = threading.Event()
        server.ping_close_started = threading.Event()
        server.sync_upgrade_started = threading.Event()
        server.sync_upgrade_closed = threading.Event()
        server.receive_condition = threading.Condition()
        server.active_receives = 0
        server.receive_released = threading.Event()
        server.ping_started = threading.Event()
        server.ping_released = threading.Event()
        server.cancel_condition = threading.Condition()
        server.cancel_started = server.cancel_closed = 0
        if tls is not None:
            server.socket = tls.wrap_socket(server.socket, server_side=True)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            yield server
        finally:
            server.shutdown()
            thread.join()


def run_android_download(args, port, tls_port, ca_path):
    adb = [args.adb]
    if args.android_serial:
        adb += ["-s", args.android_serial]
    uploaded = subprocess.run(
        [*adb, "shell", "mktemp", "-d", "/data/local/tmp/net-download.XXXXXX"],
        check=True, capture_output=True, text=True, timeout=10,
    ).stdout.strip()
    if not re.fullmatch(r"/data/local/tmp/net-download\.[A-Za-z0-9]+", uploaded):
        raise RuntimeError("adb returned an unexpected download test directory")

    binary = uploaded + "/net_download_test"
    certificate = uploaded + "/ca.pem"
    try:
        device = subprocess.run(
            [*adb, "shell", "getprop", "ro.build.characteristics"],
            check=True, capture_output=True, text=True, timeout=10,
        ).stdout.strip()
        print(f"Running HTTP download tests on Android ({device})", flush=True)
        for local, remote in ((args.binary, binary),
                              (args.android_runtime, uploaded + "/libc++_shared.so"),
                              (ca_path, certificate)):
            subprocess.run([*adb, "push", str(local), remote], check=True, timeout=30)
        subprocess.run([*adb, "shell", "chmod", "700", binary], check=True, timeout=10)
        with ExitStack() as mappings:
            host = "127.0.0.1" if args.android_reverse else "10.0.2.2"
            if args.android_reverse:
                # ADB tracks reverse bindings by the requested device endpoint.
                for fixture_port in (port, tls_port):
                    endpoint = f"tcp:{fixture_port}"
                    subprocess.run([*adb, "reverse", "--no-rebind", endpoint, endpoint],
                                   check=True, timeout=10)
                    mappings.callback(subprocess.run, [*adb, "reverse", "--remove", endpoint],
                                      timeout=10, check=False)
            command = shlex.join([
                "env", f"LD_LIBRARY_PATH={uploaded}", f"TMPDIR={uploaded}",
                f"NO_PROXY={host}", f"no_proxy={host}",
                binary, f"http://{host}:{port}", uploaded + "/cookies.txt",
                f"https://{host}:{tls_port}", certificate,
            ])
            return subprocess.run([*adb, "shell", command], timeout=60).returncode
    finally:
        try:
            subprocess.run([*adb, "shell", "rm", "-rf", uploaded], timeout=10, check=False)
        except (OSError, subprocess.TimeoutExpired) as error:
            print(f"Could not clean up {uploaded}: {error}", file=sys.stderr)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--downloads-only", action="store_true")
    parser.add_argument("--requests-only", action="store_true")
    parser.add_argument("--apple-simulator", metavar="UDID", help="run a simulator binary on a booted Apple simulator")
    parser.add_argument("--android-runtime", type=Path, help="Run on Android using this libc++_shared.so")
    parser.add_argument("--android-serial", help="ADB serial of the Android or Wear OS device")
    parser.add_argument("--android-reverse", action="store_true",
                        help="Forward device loopback to the host fixture with adb reverse")
    parser.add_argument("--adb", default="adb", help="ADB executable")
    args = parser.parse_args()
    args.binary = args.binary.resolve()
    if not args.binary.is_file():
        parser.error("the test executable does not exist")
    if args.android_runtime and not args.android_runtime.is_file():
        parser.error("--android-runtime must point to libc++_shared.so for the test ABI")
    if args.apple_simulator and args.android_runtime:
        parser.error("choose either an Apple simulator or an Android device")
    if (args.android_serial or args.android_reverse) and not args.android_runtime:
        parser.error("--android-serial and --android-reverse require --android-runtime")
    openssl = shutil.which("openssl")
    if not openssl and (args.downloads_only or args.requests_only or args.android_runtime
                        or os.environ.get("NET_REQUIRE_TLS") == "1"):
        print("The openssl command is required to run TLS tests", file=sys.stderr)
        return 2

    env = dict(os.environ, NO_PROXY="127.0.0.1,localhost", no_proxy="127.0.0.1,localhost")
    launcher = []
    if args.apple_simulator:
        launcher = ["xcrun", "simctl", "spawn", args.apple_simulator]
        env["SIMCTL_CHILD_NO_PROXY"] = env["NO_PROXY"]
        env["SIMCTL_CHILD_no_proxy"] = env["no_proxy"]
    if not (args.downloads_only or args.requests_only or args.android_runtime):
        with run_server() as server:
            command = [*launcher, str(args.binary), "--shutdown", f"http://127.0.0.1:{server.server_port}"]
            try:
                result = subprocess.run(command, timeout=4, env=env)
            except subprocess.TimeoutExpired:
                print("HTTP process exit stalled with requests in flight", file=sys.stderr)
                return 1
            if result.returncode:
                return result.returncode

    with ExitStack() as stack:
        directory = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        server = stack.enter_context(run_server())
        command = [*launcher, str(args.binary), f"http://127.0.0.1:{server.server_port}",
                   str(directory / "network" / "cookies.txt")]
        if openssl:
            # The Android emulator exposes the host's loopback at 10.0.2.2.
            emulator_host = "10.0.2.2"
            emulator_ips = (emulator_host,) if args.android_runtime and not args.android_reverse else ()
            context = tls_context(openssl, directory, loopback_ip=args.android_reverse,
                                  additional_ips=emulator_ips)
            secure = stack.enter_context(run_server(context))
            ca = directory / "ca.pem"
            if args.android_runtime:
                return run_android_download(args, server.server_port, secure.server_port, ca)
            command.extend([str(secure.server_port), str(ca)])
        else:
            print("HTTPS and WSS fixture requires the openssl command", file=sys.stderr)
        return subprocess.run(command, timeout=30, env=env).returncode


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        print(error, file=sys.stderr)
        sys.exit(1)
