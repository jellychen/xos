"""Keep the entire HTTP wave open until every WebSocket has echoed during that wave."""

import asyncio
import base64
import hashlib
import os
import plistlib
import shutil
import struct
import subprocess
import sys
import tempfile
from contextlib import ExitStack, contextmanager
from pathlib import Path

sys.dont_write_bytecode = True
from tls_fixture import tls_context


@contextmanager
def debuggable_leaks_copy(executable, directory):
    """Sign a temporary test copy while preserving executable-relative library paths."""
    original = Path(executable).resolve()
    descriptor, filename = tempfile.mkstemp(prefix=".net-resource-leaks-", dir=original.parent)
    os.close(descriptor)
    copied = Path(filename)
    try:
        shutil.copy2(original, copied)
        entitlements = Path(directory) / "leaks.entitlements.plist"
        entitlements.write_bytes(plistlib.dumps({"com.apple.security.get-task-allow": True}))
        subprocess.run(
            ["/usr/bin/codesign", "--force", "--sign", "-", "--entitlements", str(entitlements),
             str(copied)],
            check=True, timeout=15,
        )
        yield str(copied)
    finally:
        copied.unlink(missing_ok=True)


async def read_frame(reader):
    first, second = await reader.readexactly(2)
    length = second & 127
    if length in (126, 127):
        width = 2 if length == 126 else 8
        length = int.from_bytes(await reader.readexactly(width), "big")
    mask = await reader.readexactly(4)
    data = await reader.readexactly(length)
    return first & 15, bytes(byte ^ mask[index % 4] for index, byte in enumerate(data))


def write_frame(writer, opcode, data):
    writer.write(struct.pack("BB", 128 | opcode, len(data)) + data)


class LoadServer:
    def __init__(self, http_count, ws_count):
        self.http_count = http_count
        self.ws_count = ws_count
        self.http_live = self.http_peak = 0
        self.http_waiting = set()
        self.http_arrivals = asyncio.Event()
        self.http_early_closes = 0
        self.ws_live = self.ws_peak = 0
        self.overlap = 0
        self.http_resets = 0
        self.http_stalls = 0
        self.ws_drops = 0
        self.http_peak_reached = asyncio.Event()
        self.release_http = asyncio.Event()
        self.resource_arrived = 0
        self.resource_waves = 0
        self.resource_release = asyncio.Event()
        self.resource_cancel_expected = (http_count + 7) // 10
        self.resource_cancel_arrived = 0
        self.resource_cancel_ready = asyncio.Event()

    async def handle(self, reader, writer):
        try:
            while True:
                request = await reader.readuntil(b"\r\n\r\n")
                _, path, _ = request.split(b"\r\n", 1)[0].split(b" ", 2)
                if path == b"/resource-keep":
                    await self.resource_keep(writer)
                    continue
                if path in (b"/data", b"/data-reset", b"/data-stall", b"/data-slow"):
                    await self.http(reader, writer, path)
                elif path.startswith(b"/load-arrived/"):
                    await self.wait_http_arrivals(writer, int(path.rsplit(b"/", 1)[1]))
                    continue
                elif path in (b"/probe", b"/resource-close"):
                    writer.write(b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok")
                    await writer.drain()
                elif path == b"/resource-reset":
                    writer.write(b"HTTP/1.1 200 OK\r\nContent-Length: 20\r\nConnection: close\r\n\r\nincomplete")
                    await writer.drain()
                    writer.transport.abort()
                elif path == b"/resource-stall":
                    writer.write(b"HTTP/1.1 200 OK\r\nContent-Length: 20\r\nConnection: close\r\n\r\nincomplete")
                    await writer.drain()
                    await asyncio.sleep(0.6)
                elif path == b"/resource-cancel":
                    writer.write(b"HTTP/1.1 200 OK\r\nContent-Length: 20\r\n\r\nincomplete")
                    await writer.drain()
                    self.resource_cancel_arrived += 1
                    if self.resource_cancel_arrived == self.resource_cancel_expected:
                        self.resource_cancel_ready.set()
                    await reader.read(1)
                elif path == b"/resource-cancel-ready":
                    await self.resource_cancel_ready.wait()
                    self.resource_cancel_arrived = 0
                    self.resource_cancel_ready = asyncio.Event()
                    writer.write(b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok")
                    await writer.drain()
                elif path in (b"/ws", b"/ws-drop", b"/resource-ws", b"/resource-ws-drop"):
                    await self.websocket(request, reader, writer, path.endswith(b"-drop"),
                                         resource=path.startswith(b"/resource-"))
                return
        except (ConnectionError, asyncio.IncompleteReadError):
            pass
        finally:
            writer.close()
            try:
                await writer.wait_closed()
            except ConnectionError:
                pass

    async def resource_keep(self, writer):
        gate = self.resource_release
        self.resource_arrived += 1
        if self.resource_arrived == self.http_count:
            self.resource_arrived = 0
            self.resource_waves += 1
            self.resource_release = asyncio.Event()
            gate.set()
        await gate.wait()
        writer.write(b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok")
        await writer.drain()

    async def wait_http_arrivals(self, writer, count):
        while self.http_live < count:
            self.http_arrivals.clear()
            await self.http_arrivals.wait()
        if self.http_early_closes:
            status = b"409 Conflict"
            body = f"{self.http_early_closes} HTTP connections closed before the peak".encode()
        else:
            status = b"200 OK"
            body = str(self.http_live).encode()
        writer.write(b"HTTP/1.1 " + status + b"\r\nContent-Length: " +
                     str(len(body)).encode() + b"\r\n\r\n" + body)
        await writer.drain()

    async def http(self, reader, writer, path):
        self.http_live += 1
        self.http_peak = max(self.http_peak, self.http_live)
        self.http_waiting.add((reader, writer))
        self.http_arrivals.set()
        if self.http_live == self.http_count:
            self.http_early_closes = sum(
                pending.at_eof() or stream.is_closing() for pending, stream in self.http_waiting
            )
            if not self.http_early_closes:
                self.http_peak_reached.set()
        try:
            await self.release_http.wait()
            writer.write(b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\no")
            if path != b"/data":
                await writer.drain()
                if path == b"/data-reset":
                    self.http_resets += 1
                    await asyncio.sleep(0.03)
                    writer.transport.abort()
                    return
                if path == b"/data-stall":
                    self.http_stalls += 1
                    await reader.read(1)
                    return
                await asyncio.sleep(0.05)
            writer.write(b"k")
            await writer.drain()
        finally:
            self.http_live -= 1
            self.http_waiting.remove((reader, writer))

    async def websocket(self, request, reader, writer, drop, resource=False):
        headers = dict(line.split(b":", 1) for line in request.split(b"\r\n")[1:] if b":" in line)
        key = next(value.strip() for name, value in headers.items()
                   if name.lower() == b"sec-websocket-key")
        accept = base64.b64encode(hashlib.sha1(
            key + b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
        ).digest())
        self.ws_live += 1
        self.ws_peak = max(self.ws_peak, self.ws_live)
        writer.write(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                     b"Connection: Upgrade\r\nSec-WebSocket-Accept: " + accept + b"\r\n\r\n")
        await writer.drain()
        participated = False
        try:
            while True:
                opcode, data = await read_frame(reader)
                if opcode == 8:
                    write_frame(writer, opcode, data)
                    await writer.drain()
                    return
                if not resource:
                    await self.http_peak_reached.wait()
                write_frame(writer, opcode, data)
                await writer.drain()
                if not resource and not participated:
                    self.overlap += 1
                    participated = True
                    if self.overlap == self.ws_count:
                        self.release_http.set()
                if drop:
                    # Finish one echo under peak load, then cut the next message mid-frame.
                    partial = b"\x81\x0bpartial"
                    writer.write(partial)
                    await writer.drain()
                    await asyncio.sleep(0.03)
                    self.ws_drops += 1
                    writer.transport.abort()
                    return
        finally:
            self.ws_live -= 1


async def main():
    resources = "--resources" in sys.argv[2:]
    http_count = int(os.environ.get("NET_LOAD_HTTP", "640" if resources else "3000"))
    ws_count = int(os.environ.get("NET_LOAD_WS", "192" if resources else "400"))
    if http_count < 1 or ws_count < 1:
        raise ValueError("load counts must be positive")
    fixture = LoadServer(http_count, ws_count)
    with ExitStack() as stack:
        tmp = stack.enter_context(tempfile.TemporaryDirectory())
        args = {}
        certificate_args = []
        host = "127.0.0.1"
        if os.environ.get("NET_LOAD_TLS") == "1":
            openssl = shutil.which("openssl")
            if not openssl:
                raise RuntimeError("The TLS load test requires the openssl command")
            # Keep the TLS destination on the same address family as the listening socket.
            args["ssl"] = tls_context(openssl, Path(tmp), loopback_ip=True)
            certificate_args.append(str(Path(tmp) / "ca.pem"))
        executable = [sys.argv[1]]
        test_env = dict(os.environ, no_proxy="127.0.0.1,localhost", NO_PROXY="127.0.0.1,localhost")
        test_env.pop("NET_RESOURCE_COMPLETION_FILE", None)
        completion_file = None
        if resources and os.environ.get("NET_RESOURCE_LEAKS") == "1":
            copied = stack.enter_context(debuggable_leaks_copy(sys.argv[1], tmp))
            executable = ["/usr/bin/leaks", "--atExit", "--", copied]
            completion_file = Path(tmp) / "resource-test.complete"
            test_env["NET_RESOURCE_COMPLETION_FILE"] = str(completion_file)
        server = await asyncio.start_server(fixture.handle, host, 0, backlog=4096, **args)
        async with server:
            port = server.sockets[0].getsockname()[1]
            process = await asyncio.create_subprocess_exec(
                *executable, f"{host}:{port}", str(http_count), str(ws_count), *certificate_args,
                env=test_env,
            )
            try:
                status = await asyncio.wait_for(process.wait(), 90 if resources else 60)
            except asyncio.TimeoutError:
                process.kill()
                await process.wait()
                status = 1
            finally:
                # Connections must leave the fixture gates even when the test process fails.
                fixture.release_http.set()
                fixture.http_peak_reached.set()
                fixture.resource_release.set()
                fixture.resource_cancel_ready.set()
        if status == 0 and completion_file is not None:
            # leaks reports its own result and can return zero when the test process failed.
            if not completion_file.is_file() or completion_file.read_bytes() != b"complete\n":
                print("Resource checks did not record successful completion", file=sys.stderr)
                status = 1
    if resources:
        if status != 0:
            print(f"Keep-alive fixture: {fixture.resource_waves} complete waves, "
                  f"{fixture.resource_arrived}/{http_count} arrivals in the next wave", flush=True)
            print(f"Cancellation fixture: {fixture.resource_cancel_arrived}/"
                  f"{fixture.resource_cancel_expected} arrivals in the current wave", flush=True)
        return status
    print(f"Observed peaks: {fixture.http_peak} simultaneous HTTP requests, "
          f"{fixture.ws_peak} open WebSockets, {fixture.overlap} WebSockets exchanging data "
          "during the HTTP wave", flush=True)
    if fixture.http_early_closes:
        print(f"{fixture.http_early_closes} HTTP connections closed before the peak", file=sys.stderr)
        return 1
    if (fixture.http_peak, fixture.ws_peak, fixture.overlap) != (http_count, ws_count, ws_count):
        return 1
    if os.environ.get("NET_LOAD_FAULTS") == "1":
        print(f"Injected {fixture.http_resets} HTTP interruptions, {fixture.http_stalls} HTTP stalls "
              f"and {fixture.ws_drops} abrupt WebSocket drops", flush=True)
        if (fixture.http_resets, fixture.http_stalls, fixture.ws_drops) != (
            (http_count + 19) // 20, (http_count + 18) // 20, (ws_count + 9) // 10
        ):
            return 1
    return status


if __name__ == "__main__":
    sys.exit(asyncio.run(main()))
