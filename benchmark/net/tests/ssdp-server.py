"""Run deterministic SSDP discovery fixtures on loopback only."""

import os
import socket
import subprocess
import sys
import threading
from contextlib import ExitStack, contextmanager


GROUP = "239.255.255.250"


def replies():
    """Provide distinct advertisements alongside malformed and duplicate replies."""
    def response(name, target="upnp:rootdevice", status="200 OK", location=None):
        url = location or f"http://127.0.0.1/{name}.xml"
        return (
            f"HTTP/1.1 {status}\r\nuSn: uuid:fixture-{name}::{target}\r\n"
            f"sT: {target}\r\nLoCaTiOn: {url}\r\nSeRvEr: Fixture/1.0 UPnP/1.1\r\n"
            'Cache-Control: public, max-age = "1800"\r\n\r\n'
        ).encode("ascii")

    first = response("one")
    maximum = response("two")[:-2] + b"X-Padding: "
    maximum += b"x" * (4096 - len(maximum) - 4) + b"\r\n\r\n"
    return (
        response("wrong-target", target="urn:fixture:unrelated"),
        response("bad-status", status="2000 OK"),
        response("bad-location", location="ftp://127.0.0.1/description"),
        first.replace(b"LoCaTiOn:", b"USN: uuid:duplicate\r\nLoCaTiOn:"),
        response("too-large", location="http://127.0.0.1/" + "a" * 4100),
        maximum.replace(b"fixture-two", b"fixture-bad") + b"x",
        first,
        first,
        maximum,
    )


@contextmanager
def fixture(family, multicast=False):
    """Bind the chosen loopback fixture before the discovery starts."""
    transport = socket.socket(family, socket.SOCK_DGRAM)
    with transport:
        loopback = "::1" if family == socket.AF_INET6 else "127.0.0.1"
        transport.bind(("" if multicast else loopback, 0))
        if multicast:
            transport.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP,
                                 socket.inet_aton(GROUP) + socket.inet_aton(loopback))
        transport.settimeout(0.1)
        port = transport.getsockname()[1]
        stopping = threading.Event()
        packets = replies()

        def serve():
            while not stopping.is_set():
                try:
                    request, source = transport.recvfrom(4096)
                except TimeoutError:
                    continue
                # The multicast listener only answers this test's own loopback client.
                if source[0] != loopback:
                    continue
                if not request.startswith(b"M-SEARCH * HTTP/1.1\r\n"):
                    continue
                if b'MAN: "ssdp:discover"\r\n' not in request or not request.endswith(b"\r\n\r\n"):
                    continue
                address = GROUP if multicast else "[::1]" if family == socket.AF_INET6 else loopback
                if f"HOST: {address}:{port}\r\n".encode("ascii") not in request:
                    continue
                if multicast != (b"MX: 1\r\n" in request):
                    continue
                if b"ST: upnp:rootdevice\r\n" not in request:
                    continue
                for reply in packets:
                    transport.sendto(reply, source)

        worker = threading.Thread(target=serve)
        worker.start()
        try:
            yield port
        finally:
            stopping.set()
            worker.join()


def main():
    with ExitStack() as stack:
        ipv4 = stack.enter_context(fixture(socket.AF_INET))
        try:
            ipv6 = stack.enter_context(fixture(socket.AF_INET6))
        except OSError:
            if os.environ.get("NET_REQUIRE_IPV6") == "1":
                raise
            ipv6 = 0
        multicast = 0
        if os.environ.get("NET_TEST_SSDP_MULTICAST") == "1":
            multicast = stack.enter_context(fixture(socket.AF_INET, multicast=True))
        return subprocess.run([sys.argv[1], str(ipv4), str(ipv6), str(multicast)], timeout=15).returncode


if __name__ == "__main__":
    sys.exit(main())
