"""Exercise the service fixture from independent loopback clients."""

from __future__ import annotations

from contextlib import ExitStack
import http.client
import imaplib
import os
import poplib
import smtplib
from pathlib import Path
import socket
import ssl
import struct
import subprocess
import sys
import time
from tempfile import TemporaryDirectory
from threading import Timer


def prepare_tls(directory: Path) -> tuple[Path, ssl.SSLContext]:
    """Generate a short-lived localhost certificate and trust it only in this test."""
    cert = directory / "cert.pem"
    key = directory / "key.pem"
    bundle = directory / "identity.p12"
    config = directory / "openssl.cnf"
    config.write_text(
        "[req]\nprompt=no\ndistinguished_name=dn\nx509_extensions=ext\n"
        "[dn]\nCN=localhost\n[ext]\nsubjectAltName=DNS:localhost,IP:127.0.0.1\n",
        encoding="ascii",
    )
    subprocess.run(
        [
            "openssl", "req", "-new", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes",
            "-days", "1", "-config", str(config), "-keyout", str(key), "-out", str(cert),
        ],
        check=True,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
    )
    context = ssl.create_default_context(cafile=str(cert))
    subprocess.run(
        ["openssl", "pkcs12", "-export", "-inkey", str(key), "-in", str(cert),
         "-out", str(bundle), "-passout", "pass:fixture"],
        check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
    )
    context.maximum_version = ssl.TLSVersion.TLSv1_2
    return bundle, context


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
                assert stream.version() == "TLSv1.2"
            stream.sendall(
                b"POST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 5\r\n"
                b"Expect: 100-continue\r\n\r\n"
            )
            assert headers(stream) == b"HTTP/1.1 100 Continue\r\n\r\n"
            stream.sendall(b"abcde")
            assert headers(stream).startswith(b"HTTP/1.1 200 OK\r\n")
            assert exact(stream, 5) == b"abcde"
            assert stream.recv(1) == b""


def check_recovery(port: int) -> None:
    """A throwing handler closes only its connection and reports through the observer."""
    with socket.create_connection(("127.0.0.1", port), timeout=4) as stream:
        stream.sendall(b"GET /throws HTTP/1.1\r\nHost: localhost\r\n\r\n")
        assert stream.recv(1) == b""
    with socket.create_connection(("127.0.0.1", port), timeout=4) as stream:
        stream.sendall(b"GET /errors HTTP/1.1\r\nHost: localhost\r\n\r\n")
        assert headers(stream).startswith(b"HTTP/1.1 200 ")
        assert exact(stream, 1) == b"1"


def check_concurrent_http(port: int) -> None:
    """Fill the connection budget, then serve every admitted client."""
    with ExitStack() as connections:
        streams = [
            connections.enter_context(socket.create_connection(("127.0.0.1", port), timeout=4))
            for _ in range(64)
        ]
        # The caller also holds one incomplete request open on the same loop.
        with socket.create_connection(("127.0.0.1", port), timeout=4) as overflow:
            try:
                assert overflow.recv(1) == b""
            except ConnectionResetError:
                pass
        for stream in streams:
            stream.sendall(b"GET / HTTP/1.1\r\nHost: localhost\r\n\r\n")
        for stream in streams:
            assert headers(stream).startswith(b"HTTP/1.1 200 ")
            assert exact(stream, 10) == b"service ok"


def ws_frame(opcode: int, data: bytes, final: bool = True) -> bytes:
    """Produce one small client frame with a test mask."""
    mask = b"mask"
    assert len(data) < 126
    return bytes([(0x80 if final else 0) | opcode, 0x80 | len(data)]) + mask + bytes(
        byte ^ mask[index % 4] for index, byte in enumerate(data)
    )


def check_ws(port: int, context: ssl.SSLContext | None = None, push_port: int = 0,
             handler_failure: bool = False) -> None:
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
            if push_port:
                other = http.client.HTTPConnection("127.0.0.1", push_port, timeout=4)
                try:
                    other.request("GET", "/push")
                    assert other.getresponse().status == 200
                    assert exact(stream, 6) == b"\x81\x04push"
                finally:
                    other.close()
            if handler_failure:
                stream.sendall(ws_frame(1, b"throw"))
            else:
                stream.sendall(ws_frame(8, b"\x03\xe8"))
                assert exact(stream, 4) == b"\x88\x02\x03\xe8"
            assert stream.recv(1) == b""


def check_shared_link(port: int, context: ssl.SSLContext | None = None) -> None:
    """Exchange HTTP and then WebSocket messages over one TCP or TLS connection."""
    request = b"GET /reusable HTTP/1.1\r\nHost: localhost\r\n\r\n"
    large_request = b"GET /reusable-large HTTP/1.1\r\nHost: localhost\r\n\r\n"
    upgrade = (
        b"GET /echo HTTP/1.1\r\nHost: localhost\r\nConnection: Upgrade\r\n"
        b"Upgrade: websocket\r\nSec-WebSocket-Version: 13\r\n"
        b"Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n"
    )
    for pipelined in (False, True):
        with socket.create_connection(("127.0.0.1", port), timeout=4) as raw:
            stream = context.wrap_socket(raw, server_hostname="localhost") if context else raw
            with stream:
                stream.sendall(large_request + upgrade if pipelined else request)
                response = headers(stream)
                assert response.startswith(b"HTTP/1.1 200 OK\r\n")
                expected = b"z" * (256 * 1024) if pipelined else b"ready"
                assert b"Connection: keep-alive\r\n" in response
                assert exact(stream, len(expected)) == expected
                if not pipelined:
                    stream.sendall(request)
                    assert headers(stream).startswith(b"HTTP/1.1 200 OK\r\n")
                    assert exact(stream, 5) == b"ready"
                    stream.sendall(upgrade)
                assert headers(stream).startswith(b"HTTP/1.1 101 ")
                stream.sendall(ws_frame(1, b"same link"))
                assert exact(stream, 11) == b"\x81\x09same link"
                stream.sendall(ws_frame(8, b"\x03\xe8"))
                assert exact(stream, 4) == b"\x88\x02\x03\xe8"
                assert stream.recv(1) == b""

    with socket.create_connection(("127.0.0.1", port), timeout=4) as raw:
        stream = context.wrap_socket(raw, server_hostname="localhost") if context else raw
        with stream:
            stream.sendall(request[:-2] + b"Connection: close\r\n\r\n" + upgrade)
            assert b"Connection: close\r\n" in headers(stream)
            assert exact(stream, 5) == b"ready" and stream.recv(1) == b""


def check_status(port: int, path: str, expected: bytes) -> None:
    """Read the fixture's recorded callback state."""
    client = http.client.HTTPConnection("127.0.0.1", port, timeout=4)
    try:
        client.request("GET", path)
        response = client.getresponse()
        assert response.status == 200 and response.read() == expected
    finally:
        client.close()


def dns_query(name: str, record: int = 1, edns: bool = False) -> bytes:
    """Build a DNS test question with an optional EDNS0 capability record."""
    question = b"".join(bytes([len(label)]) + label.encode() for label in name.split("."))
    packet = struct.pack("!6H", 300, 0x0100, 1, 0, 0, int(edns))
    packet += question + b"\x00" + struct.pack("!HH", record, 1)
    if edns:
        packet += struct.pack("!BHHIH", 0, 41, 1232, 0, 0)
    return packet


def check_dns(port: int, http_port: int) -> None:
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
        stream.send(dns_query("failure.test"))
        stream.send(regular)
        assert stream.recv(65535).endswith(b"\x7f\x00\x00\x01")
        check_status(http_port, "/dns-error", b"matched")

    with socket.create_connection(address, timeout=4) as stream:
        ipv6 = dns_query("example.test", record=28)
        stream.sendall(struct.pack("!H", len(large)))
        stream.sendall(large + struct.pack("!H", len(ipv6)) + ipv6)
        response = exact(stream, struct.unpack("!H", exact(stream, 2))[0])
        assert struct.unpack("!6H", response[:12]) == (300, 0x8500, 1, 40, 0, 0)
        response = exact(stream, struct.unpack("!H", exact(stream, 2))[0])
        assert response.endswith(bytes(15) + b"\x01")


def check_mail(smtp: int, imap: int, pop3: int, smtps: int, imaps: int, pop3s: int,
               context: ssl.SSLContext | None) -> None:
    """Deliver a message and read the same bytes through both mailbox protocols."""
    message = "Subject: Delivery test\r\n\r\nHello!\r\n.dot line\r\n"
    with smtplib.SMTP("127.0.0.1", smtp, timeout=4) as client:
        assert client.noop()[0] == 250
        assert client.rset()[0] == 250
        assert client.ehlo()[0] == 250 and "size" in client.esmtp_features
        assert client.sendmail("src@example.test", ["me@example.test"], message) == {}
    client = poplib.POP3("127.0.0.1", pop3, timeout=4)
    try:
        assert "UIDL" in client.capa()
        client.user("me")
        try:
            client.pass_("incorrect")
        except poplib.error_proto:
            client.user("me")
        else:
            raise AssertionError("POP3 accepted an incorrect password")
        client.pass_("secret")
        assert client.stat()[0] == 1
        assert client.noop().startswith(b"+OK")
        assert client.rset().startswith(b"+OK")
        assert client.list()[1][0].startswith(b"1 ")
        assert client.uidl()[1] == [b"1 1"]
        assert client.top(1, 1)[1] == message.encode().splitlines()[:3]
        assert client.retr(1)[1] == message.encode().splitlines()
    finally:
        client.quit()
    with imaplib.IMAP4("127.0.0.1", imap, timeout=4) as client:
        assert client.login("me", "secret")[0] == "OK"
        assert client.noop()[0] == "OK"
        assert b"INBOX" in client.list()[1][0]
        assert b"MESSAGES 1" in client.status("INBOX", "(MESSAGES)")[1][0]
        assert client.select("INBOX", readonly=True) == ("OK", [b"1"])
        assert client.search(None, "ALL") == ("OK", [b"1"])
        status, result = client.uid("FETCH", "1", "(BODY.PEEK[])")
        assert status == "OK" and result[0][1] == message.encode()
    if context:
        with smtplib.SMTP_SSL("127.0.0.1", smtps, timeout=4, context=context) as client:
            assert client.sendmail("src@example.test", ["me@example.test"], message) == {}
        with imaplib.IMAP4_SSL("127.0.0.1", imaps, ssl_context=context, timeout=4) as client:
            assert client.login("me", "secret")[0] == "OK"
            assert client.select("INBOX", readonly=True) == ("OK", [b"2"])
            status, result = client.uid("FETCH", "2", "(BODY.PEEK[])")
            assert status == "OK" and result[0][1] == message.encode()
        client = poplib.POP3_SSL("127.0.0.1", pop3s, context=context, timeout=4)
        try:
            client.user("me")
            client.pass_("secret")
            assert client.stat()[0] == 2
            assert client.retr(2)[1] == message.encode().splitlines()
        finally:
            client.quit()


def check_ntp(port: int) -> None:
    """Check the returned NTP version, mode and timestamps."""
    token = b"ntp-data"
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as stream:
        stream.settimeout(4)
        stream.connect(("127.0.0.1", port))
        stream.send(b"\x23")
        stream.send(bytes([0x24]) + bytes(47))
        stream.send(bytes([0x13]) + bytes(47))
        for version in (3, 4):
            stream.send(bytes([version << 3 | 3]) + bytes(39) + token)
            response = stream.recv(1024)
            assert len(response) == 48 and response[0] == (version << 3 | 4)
            assert response[1] == 10 and response[24:32] == token
            seconds, fraction = struct.unpack("!II", response[40:48])
            utc = seconds - 2208988800 + fraction / (2**32)
            assert abs(time.time() - utc) < 5


def mqtt_packet(kind: int, payload: bytes) -> bytes:
    """Encode an MQTT test packet with an arbitrary remaining length."""
    header = bytearray([kind])
    remaining = len(payload)
    while remaining >= 128:
        header.append(128 | (remaining % 128))
        remaining //= 128
    header.append(remaining)
    return bytes(header) + payload


def check_mqtt(port: int) -> None:
    """Exchange a publication and verify that subscription memory is reclaimed."""
    with socket.create_connection(("127.0.0.1", port), timeout=4) as rejected:
        rejected.sendall(mqtt_packet(0x10, b"\x00\x04MQTT\x04\x82\x00\x3c"
                                          b"\x00\x06client\x00\x06denied"))
        assert exact(rejected, 4) == b"\x20\x02\x00\x04"
        assert rejected.recv(1) == b""
    with socket.create_connection(("127.0.0.1", port), timeout=4) as sub, \
         socket.create_connection(("127.0.0.1", port), timeout=4) as pub:
        for stream, name in [(sub, b"sub"), (pub, b"pub")]:
            stream.sendall(b"\x10\x0f\x00\x04MQTT\x04\x02\x00\x3c\x00\x03" + name)
            assert exact(stream, 4) == b"\x20\x02\x00\x00"
        sub.sendall(b"\x82\x0b\x00\x01\x00\x06demo/+\x01")
        assert exact(sub, 5) == b"\x90\x03\x00\x01\x00"
        pub.sendall(b"\x32\x0c\x00\x06demo/a\x00\x02ok")
        assert exact(pub, 4) == b"\x40\x02\x00\x02"
        assert exact(sub, 12) == b"\x30\x0a\x00\x06demo/aok"
        first = b"a" * (64 * 1024 - len(b"demo/+"))
        second = b"b" * 40000
        for packet_id, topic_filter, granted in [
            (3, first, 0),
            (4, first, 0),
            (5, second, 0x80),
            (6, second, None),
            (7, second, 0x80),
            (8, first, None),
            (9, second, 0),
            (10, b"demo/+", None),
            (11, second, None),
            (12, b"c" * 65535, 0),
            (13, b"d", 0),
            (14, b"e", 0x80),
        ]:
            packet = struct.pack("!HH", packet_id, len(topic_filter)) + topic_filter
            if granted is None:
                sub.sendall(mqtt_packet(0xa2, packet))
                assert exact(sub, 4) == struct.pack("!BBH", 0xb0, 2, packet_id)
            else:
                sub.sendall(mqtt_packet(0x82, packet + b"\x00"))
                reply = exact(sub, 5)
                assert reply == struct.pack("!BBHB", 0x90, 3, packet_id, granted), (packet_id, reply)
        sub.sendall(b"\xc0\x00")
        assert exact(sub, 2) == b"\xd0\x00"


def check_ssh(ssh_port: int, sftp_port: int, temporary: Path) -> None:
    """Drive encrypted exec and read-only SFTP with the installed OpenSSH clients."""
    askpass = temporary / "askpass"
    askpass.write_text("#!/bin/sh\nprintf '%s\n' secret\n", encoding="ascii")
    askpass.chmod(0o700)
    env = {**os.environ, "SSH_ASKPASS": str(askpass), "SSH_ASKPASS_REQUIRE": "force"}
    options = [
        "-F", os.devnull,
        "-o", "IdentityFile=none",
        "-o", "IdentityAgent=none",
        "-o", "StrictHostKeyChecking=accept-new",
        "-o", f"UserKnownHostsFile={temporary / 'known_hosts'}",
        "-o", "PreferredAuthentications=password",
        "-o", "NumberOfPasswordPrompts=1",
        "-o", "ConnectTimeout=4",
    ]
    incorrect = temporary / "askpass-incorrect"
    incorrect.write_text("#!/bin/sh\nprintf '%s\n' incorrect\n", encoding="ascii")
    incorrect.chmod(0o700)
    result = subprocess.run(
        ["ssh", *options, "-p", str(ssh_port), "me@127.0.0.1", "hello"],
        capture_output=True, timeout=8, env={**env, "SSH_ASKPASS": str(incorrect)},
    )
    assert result.returncode == 255 and not result.stdout, result.stderr
    result = subprocess.run(
        ["ssh", *options, "-p", str(ssh_port), "me@127.0.0.1", "hello"],
        capture_output=True, timeout=8, env=env,
    )
    assert result.returncode == 7 and result.stdout == b"me: hello\n", result.stderr
    result = subprocess.run(
        ["ssh", *options, "-T", "-p", str(ssh_port), "me@127.0.0.1"],
        input=b"", capture_output=True, timeout=8, env=env,
    )
    assert result.returncode == 255 and not result.stdout, result.stderr
    result = subprocess.run(
        ["ssh", *options, "-p", str(ssh_port), "me@127.0.0.1", "large"],
        capture_output=True, timeout=8, env=env,
    )
    assert result.returncode == 0 and result.stdout == b"s" * (384 * 1024), result.stderr
    try:
        result = subprocess.run(
            ["sftp", *options, "-P", str(sftp_port), "me@127.0.0.1"],
            input="ls\nget /readme.txt downloaded.txt\nget /large.bin large-copy.bin\nbye\n", cwd=temporary, text=True,
            capture_output=True, timeout=8, env=env,
        )
    except subprocess.TimeoutExpired as error:
        raise AssertionError((error.stdout, error.stderr)) from error
    assert result.returncode == 0 and "readme.txt" in result.stdout, result.stderr
    assert (temporary / "downloaded.txt").read_bytes() == b"hello from sftp\n"
    assert (temporary / "large-copy.bin").read_bytes() == b"f" * (256 * 1024)


def run(binary: str, mode: str, temporary: Path) -> None:
    """Run the fixture and keep an incomplete request open during other protocol exchanges."""
    args = [binary]
    context = None
    test_ssh = mode in ("tls", "ssh", "ssh-pem")
    if mode in ("tls", "tls-only", "ssh", "ssh-pem"):
        bundle, trust = prepare_tls(temporary)
        host_key = temporary / "host.pem"
        if mode in ("tls", "ssh-pem"):
            subprocess.run(
                ["openssl", "ec", "-in", str(temporary / "key.pem"), "-out", str(host_key)],
                check=True, capture_output=True,
            )
        if mode == "tls":
            args.extend([str(bundle), "fixture", "both", str(host_key)])
        elif mode == "ssh-pem":
            args.extend([str(host_key), "", "ssh"])
        else:
            args.extend([str(bundle), "fixture", "ssh" if mode == "ssh" else "tls"])
        if mode in ("tls", "tls-only"):
            context = trust
    with subprocess.Popen(args, stdout=subprocess.PIPE, text=True) as server:
        deadline = Timer(25, server.kill)
        deadline.start()
        try:
            assert server.stdout is not None
            ports = server.stdout.readline()
            assert ports, f"service fixture failed to start (status {server.poll()})"
            (http, ws, dns, ipv6, https, wss, smtp, imap, pop3, ntp, mqtt,
             smtps, imaps, pop3s, ssh, sftp, http_only) = map(int, ports.split())
            with socket.create_connection(("127.0.0.1", http), timeout=4) as slow:
                slow.sendall(b"GET / HTTP/1.1\r\nHost:")
                check_http(http)
                check_http(http_only)
                check_concurrent_http(http)
                check_recovery(http)
                check_ws(http)
                check_shared_link(http)
                check_ws(ws, push_port=http)
                check_ws(ws, handler_failure=True)
                check_status(http, "/websocket-state", b"closed")
                check_dns(dns, http)
                check_mail(smtp, imap, pop3, smtps, imaps, pop3s, context)
                check_ntp(ntp)
                check_mqtt(mqtt)
                if ipv6:
                    check_http(ipv6, host="::1")
                if context:
                    check_http(https, context)
                    check_ws(https, context)
                    check_shared_link(https, context)
                    check_ws(wss, context, push_port=http)
                if test_ssh:
                    check_ssh(ssh, sftp, temporary)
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
        run(sys.argv[1], sys.argv[2], Path(directory))
