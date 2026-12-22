"""Test direct Chrome DevTools Protocol stepping over the local WebSocket endpoint."""

from __future__ import annotations

import base64
import contextlib
import hashlib
import http.client
import json
import os
import socket
import struct
import subprocess
import sys
import time
from urllib.parse import urlsplit


# Discovery addresses published by the local listener.
LOOPBACK = "127.0.0.1"
GET = "GET"
TARGET_LIST = "/json/list"
VERSION_PATH = "/json/version"
PROTOCOL_VERSION = "Protocol-Version"
EXPECTED_VERSION = "1.3"
TARGET_TYPE = "type"
NODE_TARGET = "node"
DEBUGGER_URL = "webSocketDebuggerUrl"
FRONTEND_URL = "devtoolsFrontendUrl"
FRONTEND_PREFIX = "devtools://devtools/bundled/js_app.html?v8only=true&ws="
WEBSOCKET_SCHEME = "ws://"

# HTTP upgrade and server challenge.
READ_BINARY = "rb"
SWITCHING_PROTOCOLS = b" 101 "
WEBSOCKET_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
ACCEPT_HEADER = "Sec-WebSocket-Accept"
UPGRADE_REQUEST = (
    "GET {path} HTTP/1.1\r\nHost: {host}\r\n"
    "Origin: devtools://devtools\r\nConnection: keep-alive, Upgrade\r\nUpgrade: websocket\r\n"
    "Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n"
)

# Extended frame lengths and expected unmasked control frames.
LENGTH16 = "!H"
LENGTH64 = "!Q"
EMPTY_PAYLOAD = b""
INITIAL_PING = b"hi"
INITIAL_PONG = b"\x8a\x02hi"
FRAGMENT_PING = b"mid"
FRAGMENT_PONG = b"\x8a\x03mid"
NORMAL_CLOSE = b"\x88\x02\x03\xe8"

# Protocol envelope and remote object fields.
MESSAGE_ID = "id"
METHOD = "method"
PARAMS = "params"
RESULT = "result"
VALUE = "value"
NAME = "name"
OBJECT_ID = "objectId"

# Expressions and data used by the idle and shared-context targets.
IDLE_MODE = "--idle"
SHARED_CONTEXT_MODE = "--shared-context"
UNIQUE_ID = "uniqueId"
QUICKJS_CONTEXT = "quickjs.1"
EVALUATE = "Runtime.evaluate"
RELEASE_OBJECT_GROUP = "Runtime.releaseObjectGroup"
BUSY_LOOP = "while (true) {}"
SETTINGS = "settings"
STEP = "step"
WATCH_GROUP = "watch"
FINISH_IDLE = "finishIdle()"

# Split a multi-byte character between frames and exercise the 64-bit length field.
UTF8_SAMPLE = "测试"
FRAGMENT_ID = 77
FRAGMENTED_COMMAND = json.dumps(
    {MESSAGE_ID: FRAGMENT_ID, METHOD: EVALUATE, PARAMS: {"expression": repr(UTF8_SAMPLE)}},
    ensure_ascii=False,
).encode()
LARGE_TEXT = "a" * 70000


def frame(opcode: int, data: bytes, final: bool = True) -> bytes:
    """Build a masked client frame, including extended lengths for large CDP commands."""
    size = len(data)
    first = opcode | (0x80 if final else 0)
    if size < 126:
        prefix = bytes([first, 0x80 | size])
    elif size <= 65535:
        prefix = bytes([first, 0xFE]) + struct.pack(LENGTH16, size)
    else:
        prefix = bytes([first, 0xFF]) + struct.pack(LENGTH64, size)
    mask = os.urandom(4)
    return prefix + mask + bytes(byte ^ mask[i % 4] for i, byte in enumerate(data))


class Client:
    """Read and write the WebSocket frames used by the local CDP fixture."""

    def __init__(self, url: str, initial: bytes = EMPTY_PAYLOAD):
        address = urlsplit(url)
        self.socket = socket.create_connection((address.hostname, address.port), timeout=5)
        self.stream = self.socket.makefile(READ_BINARY)
        key = base64.b64encode(os.urandom(16)).decode()
        request = UPGRADE_REQUEST.format(path=address.path, host=address.netloc, key=key)
        self.socket.sendall(request.encode() + initial)
        status = self.stream.readline()
        assert SWITCHING_PROTOCOLS in status, status
        headers = http.client.parse_headers(self.stream)
        challenge = (key + WEBSOCKET_GUID).encode()
        expected = base64.b64encode(hashlib.sha1(challenge).digest()).decode()
        assert headers[ACCEPT_HEADER] == expected, headers
        self.next_id = 0
        self.events: list[dict] = []

    def close(self) -> None:
        """Disconnect the debugger and release the stream."""
        self.stream.close()
        self.socket.close()

    def send(self, opcode: int, data: bytes) -> None:
        """Write one masked client WebSocket frame."""
        self.socket.sendall(frame(opcode, data))

    def read(self) -> dict:
        """Read the next protocol message, responding to WebSocket pings."""
        while True:
            bits = self.stream.read(2)
            assert len(bits) == 2, ("WebSocket closed", self.events[-6:])
            opcode, length = bits[0] & 15, bits[1] & 127
            if length == 126:
                length = struct.unpack(LENGTH16, self.stream.read(2))[0]
            elif length == 127:
                length = struct.unpack(LENGTH64, self.stream.read(8))[0]
            data = self.stream.read(length)
            if opcode == 9:
                self.send(10, data)
            else:
                assert opcode == 1, f"unexpected WebSocket opcode {opcode}"
                return json.loads(data)

    def response(self, method: str, **params) -> dict:
        """Return the matching reply and retain interleaved notifications."""
        self.next_id += 1
        command = {MESSAGE_ID: self.next_id, METHOD: method, PARAMS: params}
        self.send(1, json.dumps(command).encode())
        while True:
            message = self.read()
            if message.get(MESSAGE_ID) == self.next_id:
                return message
            self.events.append(message)

    def command(self, method: str, **params) -> dict:
        """Require success and return the command result."""
        message = self.response(method, **params)
        assert "error" not in message, (method, message)
        return message.get(RESULT, {})

    def event(self, method: str) -> dict:
        """Wait for a protocol notification with the specified method."""
        for index, message in enumerate(self.events):
            if message.get(METHOD) == method:
                return self.events.pop(index)
        while True:
            message = self.read()
            if message.get(METHOD) == method:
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


def discovery_document(port: int, path: str) -> dict | list:
    """Read a JSON discovery response from the local listener."""
    connection = http.client.HTTPConnection(LOOPBACK, port, timeout=4)
    try:
        connection.request(GET, path)
        response = connection.getresponse()
        assert response.status == 200, response.status
        return json.loads(response.read())
    finally:
        connection.close()


def discover(port: int) -> str:
    """Check that the Chrome frontend and the WebSocket URL address the same target."""
    targets = discovery_document(port, TARGET_LIST)
    assert isinstance(targets, list) and len(targets) == 1, targets
    target_info = targets[0]
    assert target_info[TARGET_TYPE] == NODE_TARGET, target_info
    url = target_info[DEBUGGER_URL]
    assert url.startswith(WEBSOCKET_SCHEME), url
    assert target_info[FRONTEND_URL] == FRONTEND_PREFIX + url[len(WEBSOCKET_SCHEME):], target_info
    return url


def finished(process: subprocess.Popen) -> None:
    """Check that JavaScript completed with its expected result."""
    stdout, _ = process.communicate(timeout=5)
    assert process.returncode == 0 and "RESULT 42" in stdout, (process.returncode, stdout)


def check_transport(executable: str) -> None:
    """Exercise handshake, fragmented UTF-8, control frames, reconnect and 64-bit lengths."""
    with target(executable, IDLE_MODE) as (process, port):
        version = discovery_document(port, VERSION_PATH)
        assert isinstance(version, dict) and version[PROTOCOL_VERSION] == EXPECTED_VERSION, version
        url = discover(port)
        with contextlib.closing(Client(url, frame(9, INITIAL_PING))) as client:
            assert client.stream.read(len(INITIAL_PONG)) == INITIAL_PONG
            assert discover(port) == url
            split = FRAGMENTED_COMMAND.index(UTF8_SAMPLE.encode()) + 1
            first = frame(1, FRAGMENTED_COMMAND[:split], False)
            client.socket.sendall(first + frame(9, FRAGMENT_PING))
            assert client.stream.read(len(FRAGMENT_PONG)) == FRAGMENT_PONG
            client.send(0, FRAGMENTED_COMMAND[split:])
            answer = client.read()
            assert answer[MESSAGE_ID] == FRAGMENT_ID, answer
            assert answer[RESULT][RESULT][VALUE] == UTF8_SAMPLE, answer
            client.send(8, struct.pack(LENGTH16, 1000))
            assert client.stream.read(len(NORMAL_CLOSE)) == NORMAL_CLOSE
            assert client.stream.read(1) == EMPTY_PAYLOAD
        with contextlib.closing(Client(url)) as client:
            answer = client.command(EVALUATE, expression=repr(LARGE_TEXT), returnByValue=True)
            assert answer[RESULT][VALUE] == LARGE_TEXT
            client.command(EVALUATE, expression=FINISH_IDLE)
        finished(process)


def exercise(executable: str) -> None:
    """Exercise managed startup, idle polling, stepping and recovery from absent clients."""
    check_transport(executable)
    for mode in ("--unattached", "--wait-timeout", "--restart"):
        with target(executable, mode) as (process, _):
            finished(process)

    for mode in (IDLE_MODE, SHARED_CONTEXT_MODE):
        with target(executable, mode) as (process, port):
            with contextlib.closing(Client(discover(port))) as client:
                client.command("Runtime.enable")
                context = client.event("Runtime.executionContextCreated")["params"]["context"]
                if context.get(UNIQUE_ID) == QUICKJS_CONTEXT and mode == IDLE_MODE:
                    interrupted = client.command(EVALUATE, expression=BUSY_LOOP)
                    assert "exceptionDetails" in interrupted, interrupted
                remote = client.command(EVALUATE, expression=SETTINGS, objectGroup=WATCH_GROUP)
                handle = remote[RESULT][OBJECT_ID]
                fields = client.command("Runtime.getProperties", objectId=handle, ownProperties=True)
                assert any(item[NAME] == STEP and item[VALUE][VALUE] == 1
                           for item in fields[RESULT]), fields
                client.command(RELEASE_OBJECT_GROUP, objectGroup=WATCH_GROUP)
                expired = client.response("Runtime.getProperties", objectId=handle, ownProperties=True)
                assert "error" in expired, expired
                result = client.command(
                    EVALUATE,
                    expression="finishIdle(); typeof rootOnly === 'undefined' && host.add(START, 2)",
                    returnByValue=True,
                )
                assert result[RESULT][VALUE] == 42, result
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
                    script = first["location"]["scriptId"]
                    source = client.command("Debugger.getScriptSource", scriptId=script)
                    assert "function plusOne(value)" in source["scriptSource"], source
                    points = client.command("Debugger.getPossibleBreakpoints",
                                            start={"scriptId": script, "lineNumber": 0})
                    assert any(item["lineNumber"] == 5 for item in points["locations"]), points
                    value = client.command(
                        "Debugger.evaluateOnCallFrame",
                        callFrameId=first["callFrameId"],
                        expression="START + settings.step + host.add(0, 1)",
                        returnByValue=True,
                    )
                    assert value[RESULT][VALUE] == 42, value
                    client.command("Debugger.stepInto")
                    stepped = client.event("Debugger.paused")["params"]["callFrames"][0]
                    assert stepped["functionName"] == "plusOne", stepped
                    scope = stepped["scopeChain"][0]["object"]["objectId"]
                    locals_ = client.command("Runtime.getProperties", objectId=scope, ownProperties=True)
                    assert any(item[NAME] == VALUE and item[VALUE][VALUE] == 40
                               for item in locals_[RESULT]), locals_
                    watch = client.command("Debugger.evaluateOnCallFrame",
                                           callFrameId=stepped["callFrameId"],
                                           expression="value + settings.step", returnByValue=True)
                    assert watch[RESULT][VALUE] == 41, watch
                    client.command("Debugger.stepOver")
                    client.event("Debugger.paused")
                    client.command("Debugger.resume")
                    hit = client.event("Debugger.paused")["params"]
                    assert breakpoint in hit["hitBreakpoints"], hit
                    assert hit["callFrames"][0]["location"]["lineNumber"] == 5, hit
                    client.command("Debugger.resume")
                elif mode == "--test":
                    client.command("Debugger.stepInto")
                    inner = client.event("Debugger.paused")["params"]["callFrames"]
                    assert inner[0]["functionName"] == "plusOne", inner
                    client.command("Debugger.stepOut")
                    outer = client.event("Debugger.paused")["params"]["callFrames"]
                    assert len(outer) < len(inner) and outer[0]["location"]["lineNumber"] in (3, 4), outer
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
