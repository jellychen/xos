"""Check the optional WebDAV program from an independent host HTTP client."""

import argparse
import base64
import os
import subprocess
from http.client import HTTPConnection
from pathlib import Path
import re
import socket
import tempfile
import time
from xml.etree import ElementTree

from smoke import MINIOS, boot, expect_arm64_boot, make


def port(kind):
    """Ask the host for an unused loopback port."""
    with socket.socket(socket.AF_INET, kind) as handle:
        handle.bind(("127.0.0.1", 0))
        return handle.getsockname()[1]


def native_mount(endpoint, password):
    """Use an isolated macOS mount, then detach before the test server shuts down."""
    target = Path(tempfile.mkdtemp(prefix="minios-drive-")).resolve()
    script = r"""
set timeout 15
log_user 0
spawn /sbin/mount_webdav -i -S -o nobrowse http://127.0.0.1:$env(PORT)/ $env(NODE)
expect {
    -nocase -re "user.*:" { send "mini\r"; exp_continue }
    -nocase -re "password.*:" { send "$env(PASS)\r"; exp_continue }
    eof { exit [lindex [wait] 3] }
    timeout { exit 2 }
}
"""
    try:
        env = {**os.environ, "PORT": str(endpoint), "PASS": password.decode(), "NODE": str(target)}
        subprocess.run(["/usr/bin/expect", "-c", script], env=env, check=True, timeout=20)
        if not target.is_mount() or (target / "saved.bin").read_bytes() != b"persist":
            raise AssertionError("native mount read failed")
        (target / "write.bin").write_bytes(b"roundtrip")
    finally:
        if target.is_mount():
            subprocess.run(["/sbin/umount", target], check=True)
        target.rmdir()


def check(folder, writable, mount=False):
    """Build one service policy and exercise it through the emulated network."""
    config = folder / "webdav.lua"
    template = (MINIOS / "xmake.config.lua").read_text()
    for key, value in (("webdav", "true"), ("webdav_write", str(writable).lower())):
        template = re.sub(rf"(\b{key}\s*=\s*)(true|false)", rf"\g<1>{value}", template)
    config.write_text(template)
    endpoint = port(socket.SOCK_STREAM)
    settings = ("ARCH=arm64", "SMP=1", f"BUILD={folder}", f"MODULE_CONFIG={config}",
                "WEBDAV_BIND=127.0.0.1", f"WEBDAV_PORT={endpoint}", f"UDP_PORT={port(socket.SOCK_DGRAM)}",
                f"TCP_PORT={port(socket.SOCK_STREAM)}")
    disk = folder / "minios-data.raw"
    make(*settings, str(disk), "size-check")

    def verify(console):
        expect_arm64_boot(console, False)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"exec webdav\r")
        console.expect(b"exec webdav\r\nWebDAV mini ")
        password = console.line()
        credential = "Basic " + base64.b64encode(b"mini:" + password).decode()

        def request(method, path, status, body=None, auth=True, **extra):
            headers = {"Authorization": credential} if auth else {}
            client = HTTPConnection("127.0.0.1", endpoint, timeout=10)
            try:
                client.request(method, path, body=body, headers={**headers, **extra})
                response = client.getresponse()
                data = response.read()
                if response.status != status:
                    raise AssertionError((method, path, response.status, status))
                if method == "LOCK" and status == 200:
                    return response.getheader("Lock-Token")
                return data
            finally:
                client.close()

        request("GET", "/", 401, auth=False)
        request("GET", "/", 401, Authorization="Basic incorrect")
        request("GET", "/../bin/sh", 403)
        request("GET", "/%2e%2e", 403)
        request("OPTIONS", "/", 200)
        if not writable:
            request("PUT", "/test.bin", 405, b"test")
            request("GET", "/test.bin", 404)
            request("DELETE", "/saved.bin", 405)
            if request("GET", "/saved.bin", 200) != b"persist":
                raise AssertionError("missing committed upload")
            request("GET", "/", 200)
            print("WebDAV read-only PASS", flush=True)
            return
        payload = bytes(range(256)) * 32
        request("PUT", "/test.bin", 201, payload)
        request("HEAD", "/test.bin", 200)
        lock = (b'<lockinfo xmlns="DAV:"><lockscope><exclusive/></lockscope>'
                b'<locktype><write/></locktype></lockinfo>')
        token = request("LOCK", "/test.bin", 200, lock)
        if not token:
            raise AssertionError("missing write lease")
        request("DELETE", "/test.bin", 423)
        request("PUT", "/test.bin", 423, b"blocked")
        request("LOCK", "/test.bin", 423, lock)
        request("PUT", "/test.bin", 204, payload, If=f"({token})")
        request("UNLOCK", "/test.bin", 409, **{"Lock-Token": "<invalid>"})
        request("UNLOCK", "/test.bin", 204, **{"Lock-Token": token})
        if b"/test.bin" not in request("GET", "/", 200):
            raise AssertionError("missing browser link")
        properties = b'<propfind xmlns="DAV:"><allprop/></propfind>'
        listing = ElementTree.fromstring(request("PROPFIND", "/", 207, properties, Depth="1"))
        if "/test.bin" not in [node.text for node in listing.iter("{DAV:}href")]:
            raise AssertionError("missing WebDAV entry")
        samples = []
        for _ in range(5):
            start = time.monotonic_ns()
            if request("GET", "/test.bin", 200) != payload:
                raise AssertionError("binary content differs")
            samples.append(time.monotonic_ns() - start)
        request("PUT", "/test.bin", 204, b"new")
        if request("GET", "/test.bin", 200) != b"new":
            raise AssertionError("replacement failed")
        request("DELETE", "/test.bin", 204)
        request("GET", "/test.bin", 404)
        request("PUT", "/saved.bin", 201, b"persist")
        if mount:
            native_mount(endpoint, password)
            if request("GET", "/write.bin", 200) != b"roundtrip":
                raise AssertionError("native mount write failed")
            print("WebDAV native mount PASS", flush=True)
        print("WebDAV read-write PASS ns", samples, flush=True)

    boot(settings, "run-system-command", 20, verify)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mount", action="store_true", help="Also mount a temporary macOS drive")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="minios-webdav-") as work:
        for write in (True, False):
            check(Path(work).resolve(), write, args.mount)
