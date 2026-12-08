"""Run the FTP, MQTT, NTP, DHCPv4 and SNMPv2c clients against loopback fixtures."""

import os
import shutil
import socket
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

FTP_DATA = b"binary\x00data"
MQTT_DATA = b"a\x00" + b"b" * 5000
TOPIC = b"fixture/data"


def mqtt_packet(kind, payload):
    size = len(payload)
    header = bytearray((kind,))
    while size >= 128:
        header.append(size % 128 | 128)
        size //= 128
    header.append(size)
    return header + payload


def mqtt_read(stream):
    first = stream.read(1)
    if not first:
        return 0, b""
    size = 0
    for shift in (0, 7, 14, 21):
        byte = stream.read(1)[0]
        size |= (byte & 127) << shift
        if byte < 128:
            break
    data = bytearray()
    while len(data) < size:
        chunk = stream.read(size - len(data))
        if not chunk:
            raise ConnectionError("MQTT packet ended early")
        data.extend(chunk)
    return first[0] & 0xf0, bytes(data)


def ber(tag, value):
    if len(value) >= 128:
        raise ValueError("Unexpected long fixture value")
    return bytes((tag, len(value))) + value


def read_ber(data):
    tag, length = data[:2]
    return tag, data[2:2 + length], data[2 + length:]


class Handler(socketserver.BaseRequestHandler):
    def ftp(self, stream):
        passive = None
        protect_data = False
        upgrade_pending = self.server.upgrade
        upgraded_stream = ExitStack()
        try:
            stream.write(b"220 fixture FTP\r\n")
            while line := stream.readline():
                command, _, value = line.rstrip(b"\r\n").partition(b" ")
                if command == b"AUTH" and value in (b"TLS", b"SSL") and upgrade_pending:
                    stream.write(b"234 begin TLS negotiation\r\n")
                    protected = upgraded_stream.enter_context(
                        self.server.tls.wrap_socket(self.request, server_side=True))
                    stream = upgraded_stream.enter_context(protected.makefile("rwb", buffering=0))
                    upgrade_pending = False
                elif upgrade_pending:
                    stream.write(b"534 TLS required\r\n")
                    return
                elif command == b"USER":
                    stream.write(b"331 password required\r\n")
                elif command == b"PASS":
                    stream.write(b"230 authenticated\r\n")
                elif command == b"PWD":
                    stream.write(b'257 "/"\r\n')
                elif command == b"TYPE":
                    stream.write(b"200 type selected\r\n")
                elif command == b"PBSZ":
                    stream.write(b"200 buffer size accepted\r\n")
                elif command == b"PROT" and self.server.tls:
                    protect_data = value == b"P"
                    stream.write(b"200 protection set\r\n")
                elif command == b"SIZE":
                    data = self.server.files.get(value)
                    stream.write(f"213 {len(data)}\r\n".encode() if data is not None else b"550 missing\r\n")
                elif command in (b"EPSV", b"PASV"):
                    if passive:
                        passive.close()
                    passive = socket.socket()
                    passive.settimeout(2)
                    passive.bind(("127.0.0.1", 0))
                    passive.listen()
                    port = passive.getsockname()[1]
                    if command == b"EPSV":
                        stream.write(f"229 Extended Passive Mode (|||{port}|)\r\n".encode())
                    else:
                        stream.write(f"227 Passive Mode (127,0,0,1,{port // 256},{port % 256})\r\n".encode())
                elif command in (b"RETR", b"STOR", b"NLST") and passive:
                    if self.server.tls and not protect_data:
                        stream.write(b"534 data channel protection required\r\n")
                        continue
                    if command == b"RETR" and value not in self.server.files:
                        stream.write(b"550 missing\r\n")
                        continue
                    stream.write(b"150 transferring\r\n")
                    client, _ = passive.accept()
                    if protect_data:
                        client = self.server.tls.wrap_socket(client, server_side=True)
                    with client:
                        if command == b"RETR":
                            content = self.server.files[value]
                            if value == b"stall":
                                client.sendall(content[:3])
                                time.sleep(1)
                                content = content[3:]
                            client.sendall(content)
                        elif command == b"NLST":
                            client.sendall(b"\r\n".join(self.server.files) + b"\r\n")
                        else:
                            received = bytearray()
                            while data := client.recv(8192):
                                received.extend(data)
                            self.server.files[value] = bytes(received)
                        if protect_data:
                            try:
                                client.settimeout(1)
                                client.unwrap().close()
                            except (ConnectionError, TimeoutError, ssl.SSLError):
                                pass
                    passive.close()
                    passive = None
                    stream.write(b"226 transfer complete\r\n")
                elif command == b"QUIT":
                    stream.write(b"221 bye\r\n")
                    return
                else:
                    stream.write(b"500 unsupported command\r\n")
        finally:
            if passive:
                passive.close()
            upgraded_stream.close()

    def mqtt(self, stream):
        kind, _ = mqtt_read(stream)
        assert kind == 0x10
        stream.write(mqtt_packet(0x20, b"\0\0"))
        kind, data = mqtt_read(stream)
        topic = struct.pack("!H", len(TOPIC)) + TOPIC
        if kind == 0x30:
            assert data == topic + MQTT_DATA
            assert mqtt_read(stream)[0] == 0xe0
            self.server.publishes += 1
        elif kind == 0x80:
            size = struct.unpack("!H", data[2:4])[0]
            filter_name = data[4:4 + size]
            assert data[4 + size:] == b"\0"
            assert filter_name in (TOPIC, b"fixture/stall", b"fixture/truncated", b"fixture/other",
                                   b"fixture/#", b"fixture/+/data", b"fixture/../branch", b"branch")
            stream.write(mqtt_packet(0x90, data[:2] + b"\0"))
            if filter_name == b"fixture/stall":
                time.sleep(1)
                return
            publication = {b"fixture/#": b"fixture", b"fixture/+/data": b"fixture//data",
                           b"fixture/../branch": b"fixture/../branch", b"branch": b"branch"}.get(
                               filter_name, TOPIC)
            message = mqtt_packet(0x30, struct.pack("!H", len(publication)) + publication + MQTT_DATA)
            stream.write(message[:60])
            if filter_name == b"fixture/truncated":
                return
            time.sleep(0.01)
            stream.write(message[60:])

    def ntp(self, data):
        assert len(data) == 48 and data[0] == 0x23
        response = bytearray(48)
        response[0:2] = b"\x24\x02"
        response[24:32] = data[40:48]
        now = time.time_ns()
        second, nanos = divmod(now, 1_000_000_000)
        stamp = struct.pack("!II", (second + 2208988800) & 0xffffffff,
                            (nanos << 32) // 1_000_000_000)
        response[32:40] = stamp
        response[40:48] = stamp
        if self.server.protocol == "ntp_unsynced":
            response[1] = 0
            return (response,)
        unrelated = bytearray(response)
        unrelated[24] ^= 1
        unrelated[1] = 1
        return (response[:32], unrelated, response)

    ntp_unsynced = ntp

    def dhcp(self, data):
        assert data[:3] == b"\x01\x01\x06" and data[236:240] == b"\x63\x82\x53\x63"
        request = data[242]
        assert request in (1, 3)
        if request == 3:
            assert b"\x32\x04\xc0\x00\x02\x14" in data
            assert b"\x36\x04\xc0\x00\x02\x01" in data
        if data[33] == 6:
            key = (data[4:8], request)
            if key not in self.server.dropped:
                self.server.dropped.add(key)
                return ()
        reply = bytearray(data[:240])
        reply[0] = 2
        reply[16:20] = bytes((192, 0, 2, 20))
        kind = 2 if request == 1 else 6 if data[33] == 7 else 5
        reply += bytes((53, 1, kind)) + bytes.fromhex(
            "3604c00002010104ffffff000304c0000201060408080808330400000e10ff")
        wrong_id = bytearray(reply)
        wrong_id[4] ^= 1
        wrong_id[16:20] = bytes((192, 0, 2, 21))
        wrong_server = bytearray(reply)
        wrong_server[248] = 99
        return (reply[:247], wrong_id, wrong_server, reply) if request == 3 else (
            reply[:247], wrong_id, reply)

    def snmp(self, data):
        tag, envelope, rest = read_ber(data)
        assert tag == 0x30 and not rest
        _, version, envelope = read_ber(envelope)
        _, community, envelope = read_ber(envelope)
        tag, request, rest = read_ber(envelope)
        assert tag == 0xa0 and version == b"\x01" and community == b"fixture" and not rest
        _, request_id, request = read_ber(request)
        _, _, request = read_ber(request)
        _, _, request = read_ber(request)
        _, bindings, _ = read_ber(request)
        _, binding, _ = read_ber(bindings)
        _, oid, _ = read_ber(binding)
        assert oid[:-1] == bytes.fromhex("2b060102010101") and oid[-1] in (0, 1, 2)
        if oid[-1] == 2:
            key = (self.client_address, request_id)
            if key not in self.server.dropped:
                self.server.dropped.add(key)
                return ()
        status = b"\x05" if oid[-1] == 1 else b"\0"

        def response(token, community_name, value):
            reply = (ber(2, token) + ber(2, status) + ber(2, b"\x01" if status == b"\x05" else b"\0")
                     + ber(0x30, ber(0x30, ber(6, oid) + ber(4, value))))
            return ber(0x30, ber(2, version) + ber(4, community_name) + ber(0xa2, reply))

        other_id = request_id[:-1] + bytes((request_id[-1] ^ 1,))
        return (b"\x30\x08\x02", response(other_id, community, b"unrelated"),
                response(request_id, b"other", b"unrelated"),
                response(request_id, community, b"Net SNMP fixture"))

    def handle(self):
        try:
            if isinstance(self.request, tuple):
                data, descriptor = self.request
                if self.server.protocol == "blackhole":
                    return
                for reply in getattr(self, self.server.protocol)(data):
                    descriptor.sendto(reply, self.client_address)
            else:
                self.request.settimeout(3)
                with self.request.makefile("rwb", buffering=0) as stream:
                    getattr(self, self.server.protocol)(stream)
        except (ConnectionError, TimeoutError, ssl.SSLError):
            pass


class IPv6Server(socketserver.UDPServer):
    address_family = socket.AF_INET6


@contextmanager
def server(protocol, udp=False, tls=None, ipv6=False, *, upgrade=False):
    if ipv6:
        factory, address = IPv6Server, "::1"
    else:
        factory = socketserver.UDPServer if udp else socketserver.ThreadingTCPServer
        address = "127.0.0.1"
    with factory((address, 0), Handler) as service:
        service.protocol = protocol
        service.tls = tls
        service.upgrade = upgrade
        service.files = {b"sample": FTP_DATA, b"stall": FTP_DATA}
        service.dropped = set()
        service.publishes = 0
        service.daemon_threads = True
        if tls and not upgrade:
            service.socket = tls.wrap_socket(service.socket, server_side=True)
        thread = threading.Thread(target=service.serve_forever, daemon=True)
        thread.start()
        try:
            yield service
        finally:
            service.shutdown()
            thread.join()


def main():
    with ExitStack() as stack:
        protocols = [
            ("ftp", False), ("mqtt", False), ("ntp", True), ("dhcp", True),
            ("snmp", True), ("blackhole", True), ("ntp_unsynced", True),
        ]
        services = [stack.enter_context(server(name, udp)) for name, udp in protocols]
        args = [sys.argv[1], *(str(service.server_address[1]) for service in services)]
        try:
            with ExitStack() as ipv6_stack:
                ipv6_services = [
                    ipv6_stack.enter_context(server(name, ipv6=True)) for name in ("ntp", "snmp")
                ]
                stack.enter_context(ipv6_stack.pop_all())
            args.extend(str(service.server_address[1]) for service in ipv6_services)
        except OSError:
            if os.environ.get("NET_REQUIRE_IPV6") == "1":
                raise
            print("IPv6 loopback unavailable, skipping NTP and SNMP over IPv6", file=sys.stderr)
            args.extend(("0", "0"))
        mqtt_servers = [services[1]]
        if os.environ.get("NET_REQUIRE_TLS_TRANSPORT") == "1":
            openssl = shutil.which("openssl")
            if not openssl:
                raise RuntimeError("openssl is required for FTPS and MQTTS tests")
            directory = Path(stack.enter_context(tempfile.TemporaryDirectory()))
            context = tls_context(openssl, directory)
            ftp = stack.enter_context(server("ftp", tls=context))
            mqtt = stack.enter_context(server("mqtt", tls=context))
            ftp_upgrade = stack.enter_context(server("ftp", tls=context, upgrade=True))
            mqtt_servers.append(mqtt)
            args.extend([str(ftp.server_address[1]), str(mqtt.server_address[1]),
                         str(directory / "ca.pem"), str(ftp_upgrade.server_address[1])])
        env = dict(os.environ, NO_PROXY="127.0.0.1,localhost", no_proxy="127.0.0.1,localhost")
        result = subprocess.run(args, env=env, timeout=35).returncode
        if result == 0 and any(service.publishes != 3 for service in mqtt_servers):
            print("MQTT fixture did not receive all three mode-specific publications", file=sys.stderr)
            return 1
        return result


if __name__ == "__main__":
    sys.exit(main())
