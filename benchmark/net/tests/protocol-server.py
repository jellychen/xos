"""Run deterministic loopback mail protocol and offline capture tests."""

import base64
import os
import shutil
import socketserver
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
from contextlib import ExitStack, contextmanager
from pathlib import Path

sys.dont_write_bytecode = True
from tls_fixture import tls_context

MESSAGE = b"Subject: Net fixture\r\n\r\n.Test body\r\n"


class MailHandler(socketserver.StreamRequestHandler):
    def respond(self, data):
        self.wfile.write(data)

    def start_tls(self):
        self.rfile.close()
        self.wfile.close()
        self.request = self.server.upgrade_tls.wrap_socket(self.connection, server_side=True)
        self.setup()
        self.upgrade_pending = False

    def smtp(self):
        authenticated = False
        sender_ok = False
        recipients = set()
        self.respond(b"220 fixture ESMTP\r\n")
        while line := self.rfile.readline():
            command = line.upper()
            if command.startswith((b"EHLO ", b"HELO ")):
                capability = b"STARTTLS" if self.upgrade_pending else b"AUTH PLAIN"
                self.respond(b"250-fixture\r\n250-" + capability + b"\r\n250 SIZE 1048576\r\n")
            elif command == b"STARTTLS\r\n" and self.upgrade_pending:
                self.respond(b"220 ready for TLS\r\n")
                self.start_tls()
            elif self.upgrade_pending:
                self.respond(b"530 TLS required\r\n")
                return
            elif command.startswith(b"AUTH PLAIN"):
                fields = line.split()
                if len(fields) == 2:
                    self.respond(b"334 \r\n")
                value = fields[2] if len(fields) == 3 else self.rfile.readline().strip()
                authenticated = value == base64.b64encode(b"\x00fixture\x00password")
                self.respond(b"235 authenticated\r\n" if authenticated else b"535 bad credential\r\n")
            elif command.startswith(b"MAIL FROM:"):
                sender_ok = authenticated and command.startswith(b"MAIL FROM:<SENDER@EXAMPLE.TEST>")
                self.respond(b"250 sender\r\n")
            elif command.startswith(b"RCPT TO:"):
                recipients.add(command.strip())
                self.respond(b"250 recipient\r\n")
            elif command == b"DATA\r\n":
                self.respond(b"354 send message\r\n")
                rows = []
                while row := self.rfile.readline():
                    if row == b".\r\n":
                        break
                    rows.append(row)
                good = (sender_ok and recipients == {b"RCPT TO:<FIRST@EXAMPLE.TEST>",
                                                      b"RCPT TO:<SECOND@EXAMPLE.TEST>"}
                        and b"".join(rows) == MESSAGE.replace(b"\r\n.", b"\r\n.."))
                self.respond(b"250 message accepted\r\n" if good else b"554 unexpected message\r\n")
            elif command == b"QUIT\r\n":
                self.respond(b"221 bye\r\n")
                return
            else:
                self.respond(b"500 unsupported command\r\n")

    def imap(self):
        authenticated = False
        self.respond(b"* OK IMAP fixture\r\n")
        while line := self.rfile.readline():
            tag, _, command = line.rstrip(b"\r\n").partition(b" ")
            name = command.upper()
            reply = b""
            status = b" OK completed\r\n"
            auth_command = name.startswith((b"LOGIN ", b"AUTHENTICATE "))
            if (auth_command and self.server.forbidden_imap_auth is not None
                    and (self.upgrade_pending or self.server.imap_auth == "disabled")):
                self.server.forbidden_imap_auth.set()
            if name == b"CAPABILITY":
                extensions = b""
                if self.upgrade_pending:
                    extensions = b" STARTTLS LOGINDISABLED"
                    if self.server.imap_auth == "challenge":
                        extensions += b" AUTH=PLAIN SASL-IR"
                elif self.server.imap_auth == "disabled":
                    extensions = b" LOGINDISABLED"
                elif self.server.imap_auth == "challenge":
                    extensions = b" LOGINDISABLED AUTH=PLAIN"
                elif self.server.upgrade_tls is not None and self.server.imap_auth == "normal":
                    extensions = b" AUTH=PLAIN SASL-IR"
                reply = b"* CAPABILITY IMAP4rev1" + extensions + b"\r\n"
            elif name == b"STARTTLS" and self.upgrade_pending:
                self.respond(tag + b" OK begin TLS negotiation\r\n")
                self.start_tls()
                continue
            elif self.upgrade_pending:
                self.respond(tag + b" NO TLS required\r\n")
                return
            elif auth_command and self.server.imap_auth == "disabled":
                status = b" NO authentication disabled\r\n"
            elif (self.server.imap_auth in ("normal", "challenge")
                  and (name == b"AUTHENTICATE PLAIN" or name.startswith(b"AUTHENTICATE PLAIN "))):
                fields = command.split(maxsplit=2)
                if self.server.imap_auth == "challenge" and len(fields) != 2:
                    self.respond(tag + b" BAD wait for the authentication challenge\r\n")
                    continue
                if len(fields) == 2:
                    self.respond(b"+ \r\n")
                response = fields[2] if len(fields) == 3 else self.rfile.readline().strip()
                authenticated = response == base64.b64encode(b"\x00fixture\x00password")
                if not authenticated:
                    status = b" NO bad credential\r\n"
            elif name.startswith(b"LOGIN ") and self.server.imap_auth != "challenge":
                authenticated = command.partition(b" ")[2].replace(b'"', b"") == b"fixture password"
                if not authenticated:
                    status = b" NO bad credential\r\n"
            elif not authenticated and name != b"LOGOUT":
                status = b" NO authenticate first\r\n"
            elif name.startswith(b"LIST "):
                reply = b'* LIST (\\HasNoChildren) "/" "INBOX"\r\n'
            elif name.replace(b'"', b"") in (b"SELECT INBOX", b"SELECT ARCHIVE/2026"):
                reply = b"* 1 EXISTS\r\n* OK [UIDVALIDITY 42] valid\r\n"
            elif name == b"UID FETCH 7 BODY[]":
                reply = (f"* 1 FETCH (UID 7 BODY[] {{{len(MESSAGE)}}}\r\n".encode()
                         + MESSAGE + b")\r\n")
            elif name == b"LOGOUT":
                self.respond(b"* BYE closing\r\n" + tag + status)
                return
            else:
                status = b" BAD unsupported command\r\n"
            self.respond(reply + tag + status)

    def pop3(self):
        self.respond(b"+OK POP3 fixture\r\n")
        while line := self.rfile.readline():
            command = line.rstrip(b"\r\n")
            if command == b"CAPA":
                capability = b"STLS" if self.upgrade_pending else b"USER"
                self.respond(b"+OK capabilities\r\n" + capability + b"\r\n.\r\n")
            elif command == b"STLS" and self.upgrade_pending:
                self.respond(b"+OK ready for TLS\r\n")
                self.start_tls()
            elif self.upgrade_pending:
                self.respond(b"-ERR TLS required\r\n")
                return
            elif command in (b"USER fixture", b"PASS password"):
                self.respond(b"+OK accepted\r\n")
            elif command == b"LIST":
                self.respond(b"+OK list\r\n1 36\r\n.\r\n")
            elif command == b"RETR 1":
                self.respond(b"+OK message\r\n" + MESSAGE.replace(b"\r\n.", b"\r\n..") + b".\r\n")
            elif command == b"QUIT":
                self.respond(b"+OK bye\r\n")
                return
            else:
                self.respond(b"-ERR unsupported command\r\n")

    def handle(self):
        self.upgrade_pending = self.server.upgrade_tls is not None
        try:
            if self.server.protocol == "stall":
                time.sleep(1)
            else:
                getattr(self, self.server.protocol)()
        except (ConnectionError, TimeoutError, ssl.SSLError):
            pass


@contextmanager
def server(protocol, tls=None, *, upgrade=False, imap_auth="normal", forbidden_imap_auth=None):
    with socketserver.ThreadingTCPServer(("127.0.0.1", 0), MailHandler) as service:
        service.daemon_threads = True
        service.protocol = protocol
        service.upgrade_tls = tls if upgrade else None
        service.imap_auth = imap_auth
        service.forbidden_imap_auth = forbidden_imap_auth
        if tls and not upgrade:
            service.socket = tls.wrap_socket(service.socket, server_side=True)
        thread = threading.Thread(target=service.serve_forever, daemon=True)
        thread.start()
        try:
            yield service.server_address[1]
        finally:
            service.shutdown()
            thread.join()


def save_capture(path, link_type, frames):
    with path.open("wb") as stream:
        stream.write(struct.pack("<IHHIIII", 0xa1b2c3d4, 2, 4, 0, 0, 65535, link_type))
        for frame in frames:
            stream.write(struct.pack("<IIII", 7, 123, len(frame), len(frame)))
            stream.write(frame)


def pcapng_block(order, kind, body):
    """Frame a padded PCAPNG body with matching lengths."""
    body += bytes(-len(body) % 4)
    length = 12 + len(body)
    return struct.pack(order + "II", kind, length) + body + struct.pack(order + "I", length)


def save_native_capture_fixtures(directory, v4):
    """Write portable records that exercise formats outside the basic Ethernet fixture."""
    nano = struct.pack(">IHHIIII", 0xa1b23c4d, 2, 4, 0, 0, 65535, 101)
    nano += struct.pack(">IIII", 21, 987654321, len(v4), len(v4) + 10) + v4
    (directory / "nano.pcap").write_bytes(nano)
    (directory / "truncated.pcap").write_bytes(nano[:-1])

    def section(order):
        return pcapng_block(order, 0x0a0d0d0a, struct.pack(order + "IHHq", 0x1a2b3c4d, 1, 0, -1))

    lx = struct.pack("<HHB3xHHqHH", 9, 1, 9, 14, 8, -2, 0, 0)
    capture = section("<")
    capture += pcapng_block("<", 1, struct.pack("<HHI", 105, 0, 65535))
    capture += pcapng_block("<", 1, struct.pack("<HHI", 101, 0, 0) + lx)
    capture += pcapng_block("<", 0xbad, b"metadata")
    capture += pcapng_block("<", 6, struct.pack("<5I", 0, 0, 0, len(v4), len(v4)) + v4)
    capture += pcapng_block("<", 6, struct.pack("<5I", 1, 0, 3250123000, len(v4), len(v4) + 10) + v4)
    capture += section(">")
    capture += pcapng_block(">", 1, struct.pack(">HHIHHB3x", 101, 0, 0, 9, 1, 0x8a))
    capture += pcapng_block(">", 2, struct.pack(">HH4I", 0, 0, 0, 512, len(v4), len(v4)) + v4)
    capture += pcapng_block(">", 3, struct.pack(">I", len(v4)) + v4)
    (directory / "mixed.pcapng").write_bytes(capture)
    (directory / "bad-block.pcapng").write_bytes(capture[:-1] + bytes([capture[-1] + 1]))


def capture_files(directory):
    ethernet = bytes(12)
    arp = (bytes.fromhex("0001080006040001aabbccddeeffc0000201") + bytes(6)
           + bytes.fromhex("c0000202"))
    v4 = bytes.fromhex("4500001c0000000040010000c0000201c00002020800123400ab007a")
    v6 = (bytes.fromhex("6000000000100040") + bytes.fromhex("20010db8" + "00" * 11 + "01")
          + bytes.fromhex("20010db8" + "00" * 11 + "02")
          + bytes.fromhex("3a000000000000008000001200cd007b"))
    fragmented = v4[:6] + b"\x00\x01" + v4[8:]
    path = directory / "ethernet.pcap"
    save_capture(path, 1, [
        b"\x00", ethernet + b"\x08\x06" + arp[:-1],
        ethernet + b"\x81\x00\x00\x01\x88\xa8\x00\x02\x08\x06" + arp,
        ethernet + b"\x08\x00" + fragmented, ethernet + b"\x08\x00" + v4,
        ethernet + b"\x86\xdd" + v6[:-6], ethernet + b"\x86\xdd" + v6,
    ])
    loopback = directory / "loopback.pcap"
    save_capture(loopback, 0, (
        struct.pack("<I", 2) + v4[:-2] + struct.pack("!H", sequence)
        for sequence in range(16385)
    ))
    save_native_capture_fixtures(directory, v4)
    return path, loopback


def main():
    with ExitStack() as stack:
        directory = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        capture, loopback = capture_files(directory)
        binary = str(Path(sys.argv[1]).resolve())
        if sys.argv[2:] == ["--capture-files"]:
            return subprocess.run([binary, "--capture-files", str(directory)], timeout=25).returncode
        shutil.copyfile(capture, directory / "-")
        programs = ("smtp", "imap", "pop3")
        plain = [str(stack.enter_context(server(protocol))) for protocol in programs]
        stall = str(stack.enter_context(server("stall")))
        command = [binary, *plain, stall, str(capture), str(loopback)]
        forbidden_auth = threading.Event()
        openssl = shutil.which("openssl")
        if openssl:
            tls = tls_context(openssl, directory)
            command.extend(str(stack.enter_context(server(protocol, tls))) for protocol in programs)
            command.append(str(directory / "ca.pem"))
            command.extend(str(stack.enter_context(server(protocol, tls, upgrade=True)))
                           for protocol in programs)
            for mode in ("login", "disabled", "challenge"):
                port = stack.enter_context(server("imap", tls, upgrade=True, imap_auth=mode,
                                                  forbidden_imap_auth=forbidden_auth))
                command.append(str(port))
        elif os.environ.get("NET_REQUIRE_TLS") == "1":
            raise RuntimeError("openssl is required for TLS mail tests")
        env = dict(os.environ, NO_PROXY="localhost,127.0.0.1", no_proxy="localhost,127.0.0.1")
        result = subprocess.run(command, cwd=directory, stdin=subprocess.DEVNULL, env=env, timeout=25)
        if forbidden_auth.is_set():
            raise RuntimeError("IMAP attempted prohibited authentication")
        return result.returncode


if __name__ == "__main__":
    sys.exit(main())
