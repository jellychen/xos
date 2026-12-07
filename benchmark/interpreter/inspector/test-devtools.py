"""Test direct Chrome DevTools Protocol stepping over the local WebSocket endpoint."""

from __future__ import annotations

import base64
import contextlib
import http.client
import json
import os
import socket
import struct
import subprocess
import sys
import time
from urllib.parse import urlsplit


class Client:
    """Read and write the WebSocket frames used by the local CDP fixture."""

    def __init__(self, url: str):
        address = urlsplit(url)
        self.socket = socket.create_connection((address.hostname, address.port), timeout=5)
        self.stream = self.socket.makefile("rb")
        key = base64.b64encode(os.urandom(16)).decode()
        self.socket.sendall(
            f"GET {address.path} HTTP/1.1\r\nHost: {address.netloc}\r\n"
            "Origin: devtools://devtools\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n"
            f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n".encode()
        )
        status = self.stream.readline()
        assert b" 101 " in status, status
        while (line := self.stream.readline()) != b"\r\n":
            assert line, "WebSocket closed during handshake"
        self.next_id = 0
        self.events: list[dict] = []

    def close(self) -> None:
        """Disconnect the debugger and release the stream."""
        self.stream.close()
        self.socket.close()

    def send(self, opcode: int, data: bytes) -> None:
        """Write one masked client WebSocket frame."""
        size = len(data)
        if size < 126:
            prefix = bytes([0x80 | opcode, 0x80 | size])
        else:
            prefix = bytes([0x80 | opcode, 0xFE]) + struct.pack("!H", size)
        mask = os.urandom(4)
        self.socket.sendall(prefix + mask + bytes(byte ^ mask[i % 4] for i, byte in enumerate(data)))

    def read(self) -> dict:
        """Read the next protocol message, responding to WebSocket pings."""
        while True:
            bits = self.stream.read(2)
            assert len(bits) == 2, ("WebSocket closed", self.events[-6:])
            opcode, length = bits[0] & 15, bits[1] & 127
            if length == 126:
                length = struct.unpack("!H", self.stream.read(2))[0]
            elif length == 127:
                length = struct.unpack("!Q", self.stream.read(8))[0]
            data = self.stream.read(length)
            if opcode == 9:
                self.send(10, data)
            else:
                assert opcode == 1, f"unexpected WebSocket opcode {opcode}"
                return json.loads(data)

    def command(self, method: str, **params) -> dict:
        """Send a CDP command and wait for its response."""
        self.next_id += 1
        self.send(1, json.dumps({"id": self.next_id, "method": method, "params": params}).encode())
        while True:
            message = self.read()
            if message.get("id") == self.next_id:
                assert "error" not in message, (method, message)
                return message.get("result", {})
            self.events.append(message)

    def event(self, method: str) -> dict:
        """Wait for a protocol notification with the specified method."""
        for index, message in enumerate(self.events):
            if message.get("method") == method:
                return self.events.pop(index)
        while True:
            message = self.read()
            if message.get("method") == method:
                return message
            self.events.append(message)


@contextlib.contextmanager
def target(executable: str, mode: str):
    """Start the fixture and kill it on unexpected test failure."""
    process = subprocess.Popen([executable, mode], stdout=subprocess.PIPE, text=True)
    try:
        assert process.stdout is not None
        line = process.stdout.readline()
        assert line.startswith("PORT "), line
        yield process, int(line.split()[1])
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        if process.stdout:
            process.stdout.close()


def discover(port: int) -> str:
    """Read the Chrome inspection target advertised by the discovery endpoint."""
    connection = http.client.HTTPConnection("127.0.0.1", port, timeout=4)
    try:
        connection.request("GET", "/json/list")
        response = connection.getresponse()
        assert response.status == 200, response.status
        targets = json.loads(response.read())
        assert len(targets) == 1 and targets[0]["type"] == "node", targets
        return targets[0]["webSocketDebuggerUrl"]
    finally:
        connection.close()


def finished(process: subprocess.Popen) -> None:
    """Check that JavaScript completed with its expected result."""
    stdout, _ = process.communicate(timeout=5)
    assert process.returncode == 0 and "RESULT 42" in stdout, (process.returncode, stdout)


def exercise(executable: str) -> None:
    """Exercise managed startup, idle polling, stepping and recovery from absent clients."""
    for mode in ("--unattached", "--wait-timeout", "--restart"):
        with target(executable, mode) as (process, _):
            finished(process)

    for mode in ("--idle", "--shared-context"):
        with target(executable, mode) as (process, port):
            with contextlib.closing(Client(discover(port))) as client:
                result = client.command(
                    "Runtime.evaluate",
                    expression="finishIdle(); typeof rootOnly === 'undefined' && host.add(START, 2)",
                    returnByValue=True,
                )
                assert result["result"]["value"] == 42, result
            finished(process)

    for mode in ("--test", "--breakpoint", "--native-pause", "--timeout"):
        print(f"Checking {mode}", flush=True)
        with target(executable, mode) as (process, port):
            with contextlib.closing(Client(discover(port))) as client:
                client.command("Runtime.enable")
                client.command("Debugger.enable")
                if mode == "--breakpoint":
                    result = client.command("Debugger.setBreakpointByUrl", url="inspect-demo.js", lineNumber=5)
                    breakpoint = result["breakpointId"]
                client.command("Runtime.runIfWaitingForDebugger")
                first = client.event("Debugger.paused")["params"]["callFrames"][0]
                assert first["location"]["lineNumber"] == 3, first
                if mode == "--breakpoint":
                    value = client.command(
                        "Debugger.evaluateOnCallFrame",
                        callFrameId=first["callFrameId"],
                        expression="START + settings.step + host.add(0, 1)",
                        returnByValue=True,
                    )
                    assert value["result"]["value"] == 42, value
                    client.command("Debugger.stepInto")
                    stepped = client.event("Debugger.paused")["params"]["callFrames"][0]
                    assert stepped["functionName"] == "plusOne", stepped
                    client.command("Debugger.stepOver")
                    client.event("Debugger.paused")
                    client.command("Debugger.resume")
                    hit = client.event("Debugger.paused")["params"]
                    assert breakpoint in hit["hitBreakpoints"], hit
                    assert hit["callFrames"][0]["location"]["lineNumber"] == 5, hit
                    client.command("Debugger.resume")
                elif mode == "--test":
                    client.socket.shutdown(socket.SHUT_RDWR)
                elif mode == "--native-pause":
                    client.command("Debugger.resume")
                    # Keep the debugger attached while a second script runs without an extra pause.
                    finished(process)
                else:
                    started = time.monotonic()
                    finished(process)
                    assert time.monotonic() - started < 4, "pause timeout did not resume the script"
            if mode not in ("--native-pause", "--timeout"):
                finished(process)
    print("Inspector discovery, startup pause, breakpoint, stepping, resume, disconnect and timeout passed")


if __name__ == "__main__":
    exercise(sys.argv[1])
