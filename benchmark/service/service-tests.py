"""Exercise the service fixture from independent loopback clients."""

from __future__ import annotations

import http.client
from pathlib import Path
import socket
import ssl
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
from threading import Timer


def prepare_tls(directory: Path) -> tuple[Path, Path, ssl.SSLContext]:
    """Generate a short-lived localhost certificate and trust it only in this test."""
    cert = directory / "cert.pem"
    key = directory / "key.pem"
    config = directory / "openssl.cnf"
    config.write_text(
        "[req]\nprompt=no\ndistinguished_name=dn\nx509_extensions=ext\n"
        "[dn]\nCN=localhost\n[ext]\nsubjectAltName=DNS:localhost,IP:127.0.0.1\n",
        encoding="ascii",
    )
    subprocess.run(
        [
            "openssl", "req", "-new", "-x509", "-newkey", "rsa:2048", "-nodes",
            "-days", "1", "-config", str(config), "-keyout", str(key), "-out", str(cert),
        ],
        check=True,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
    )
    context = ssl.create_default_context(cafile=str(cert))
    context.set_alpn_protocols(["http/1.1"])
    return cert, key, context


def exact(stream: socket.socket, size: int) -> bytes:
    """Read the specified length even when transport reads are short."""
    data = bytearray()
    while len(data) < size:
        block = stream.recv(size - len(data))
        assert block, f"unexpected EOF after {len(data)} of {size} bytes"
        data.extend(block)
    return bytes(data)


def headers(stream: socket.socket) -> bytes:
    """Read one HTTP header without consuming the next protocol record."""
    data = bytearray()
    while not data.endswith(b"\r\n\r\n"):
        data.extend(exact(stream, 1))
    return bytes(data)


def check_http(port: int, context: ssl.SSLContext | None = None, host: str = "127.0.0.1") -> None:
    """Check plain and TLS HTTP status, request streaming, and a multi-record response."""
    client = (
        http.client.HTTPSConnection(host, port, timeout=4, context=context)
        if context else http.client.HTTPConnection(host, port, timeout=4)
    )
    try:
        client.request("GET", "/large")
        response = client.getresponse()
        assert response.status == 200 and response.read() == b"x" * (256 * 1024)
        client.request("HEAD", "/")
        response = client.getresponse()
        assert response.status == 200 and response.getheader("Content-Length") == "10"
        assert response.read() == b""
        client.request("POST", "/", body=iter([b"chunk ", b"body"]), encode_chunked=True)
        response = client.getresponse()
        assert response.status == 200 and response.read() == b"chunk body"
    finally:
        client.close()

    with socket.create_connection((host, port), timeout=4) as raw:
        stream = context.wrap_socket(raw, server_hostname="localhost") if context else raw
        with stream:
            if context:
                assert stream.selected_alpn_protocol() == "http/1.1"
            stream.sendall(
                b"POST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 5\r\n"
                b"Expect: 100-continue\r\n\r\n"
            )
            assert headers(stream) == b"HTTP/1.1 100 Continue\r\n\r\n"
            stream.sendall(b"abcde")
            assert headers(stream).startswith(b"HTTP/1.1 200 OK\r\n")
            assert exact(stream, 5) == b"abcde"
            assert stream.recv(1) == b""


def ws_frame(opcode: int, data: bytes, final: bool = True) -> bytes:
    """Produce one small client frame with a test mask."""
    mask = b"mask"
    assert len(data) < 126
    return bytes([(0x80 if final else 0) | opcode, 0x80 | len(data)]) + mask + bytes(
        byte ^ mask[index % 4] for index, byte in enumerate(data)
    )


def check_ws(port: int, context: ssl.SSLContext | None = None) -> None:
    """Check HTTP upgrade, fragmented messages, ping, binary echo and orderly close."""
    with socket.create_connection(("127.0.0.1", port), timeout=4) as raw:
        stream = context.wrap_socket(raw, server_hostname="localhost") if context else raw
        with stream:
            stream.sendall(
                b"GET /echo HTTP/1.1\r\nHost: localhost\r\nConnection: Upgrade\r\n"
                b"Upgrade: websocket\r\nSec-WebSocket-Version: 13\r\n"
                b"Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n"
                + ws_frame(1, b"hel", final=False)
                + ws_frame(9, b"ping")
                + ws_frame(0, b"lo")
            )
            response = headers(stream)
            assert response.startswith(b"HTTP/1.1 101 ")
            assert b"Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n" in response
            assert exact(stream, 6) == b"\x8a\x04ping"
            assert exact(stream, 7) == b"\x81\x05hello"
            stream.sendall(ws_frame(2, b"\x00\xff"))
            assert exact(stream, 4) == b"\x82\x02\x00\xff"
            stream.sendall(ws_frame(8, b"\x03\xe8"))
            assert exact(stream, 4) == b"\x88\x02\x03\xe8"
            assert stream.recv(1) == b""


def dns_query(name: str, record: int = 1, edns: bool = False) -> bytes:
    """Build a DNS test question with an optional EDNS0 capability record."""
    question = b"".join(bytes([len(label)]) + label.encode() for label in name.split("."))
    packet = struct.pack("!6H", 300, 0x0100, 1, 0, 0, int(edns))
    packet += question + b"\x00" + struct.pack("!HH", record, 1)
    if edns:
        packet += struct.pack("!BHHIH", 0, 41, 1232, 0, 0)
    return packet


def check_dns(port: int) -> None:
    """Check UDP truncation, EDNS, and pipelined TCP and IPv6 address records."""
    address = ("127.0.0.1", port)
    regular = dns_query("EXAMPLE.test")
    large = dns_query("large.test")
    large_edns = dns_query("large.test", edns=True)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as stream:
        stream.settimeout(4)
        stream.connect(address)
        stream.send(regular)
        response = stream.recv(65535)
        assert struct.unpack("!6H", response[:12]) == (300, 0x8500, 1, 1, 0, 0)
        assert response.endswith(b"\x7f\x00\x00\x01")
        stream.send(large)
        response = stream.recv(65535)
        assert len(response) <= 512 and response[2] & 2
        stream.send(large_edns)
        response = stream.recv(65535)
        assert struct.unpack("!6H", response[:12]) == (300, 0x8500, 1, 40, 0, 1)

    with socket.create_connection(address, timeout=4) as stream:
        ipv6 = dns_query("example.test", record=28)
        stream.sendall(struct.pack("!H", len(large)))
        stream.sendall(large + struct.pack("!H", len(ipv6)) + ipv6)
        response = exact(stream, struct.unpack("!H", exact(stream, 2))[0])
        assert struct.unpack("!6H", response[:12]) == (300, 0x8500, 1, 40, 0, 0)
        response = exact(stream, struct.unpack("!H", exact(stream, 2))[0])
        assert response.endswith(bytes(15) + b"\x01")


def run(binary: str, tls: bool, temporary: Path) -> None:
    """Run the fixture and keep an incomplete request open during other protocol exchanges."""
    args = [binary]
    context = None
    if tls:
        cert, key, context = prepare_tls(temporary)
        args.extend([str(cert), str(key)])
    with subprocess.Popen(args, stdout=subprocess.PIPE, text=True) as server:
        deadline = Timer(25, server.kill)
        deadline.start()
        try:
            assert server.stdout is not None
            http, ws, dns, ipv6, https, wss = map(int, server.stdout.readline().split())
            with socket.create_connection(("127.0.0.1", http), timeout=4) as slow:
                slow.sendall(b"GET / HTTP/1.1\r\nHost:")
                check_http(http)
                check_ws(http)
                check_ws(ws)
                check_dns(dns)
                if ipv6:
                    check_http(ipv6, host="::1")
                if context:
                    check_http(https, context)
                    check_ws(https, context)
                    check_ws(wss, context)
                slow.sendall(b" localhost\r\n\r\n")
                assert headers(slow).startswith(b"HTTP/1.1 200 OK")
                assert exact(slow, 10) == b"service ok"
            with socket.create_connection(("127.0.0.1", http), timeout=4) as stop:
                stop.sendall(b"GET /stop HTTP/1.1\r\nHost: localhost\r\n\r\n")
                assert server.wait(timeout=4) == 0
        finally:
            deadline.cancel()
            if server.poll() is None:
                server.kill()


if __name__ == "__main__":
    with TemporaryDirectory(prefix="service-wire-") as directory:
        run(sys.argv[1], sys.argv[2] == "tls", Path(directory))
