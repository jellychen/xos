"""Drive MOUNTv3 and NFSv3 over actual TCP with a small independent XDR client."""

from pathlib import Path
import re
import socket
import struct
import tempfile
import time

from smoke import MINIOS, boot, expect_arm64_boot, make
from webdav import port


def words(*values):
    return struct.pack(f">{len(values)}I", *values)


def opaque(data):
    return words(len(data)) + data + bytes(-len(data) % 4)


def exact(stream, count):
    result = bytearray()
    while len(result) < count:
        chunk = stream.recv(count - len(result))
        if not chunk:
            raise EOFError("short reply")
        result += chunk
    return bytes(result)


def require(condition, detail):
    if not condition:
        raise AssertionError(detail)


def exercise(endpoint, writable):
    """Require isolation, persistence and correct read/write results from the service."""
    address = ("127.0.0.1", endpoint)
    xid = 0
    with socket.create_connection(address, 5) as mount, socket.create_connection(address, 5) as files:
        def rpc(proc, body=b"", status=0, program=100003, fragmented=False, accept=0):
            nonlocal xid
            xid += 1
            stream = mount if program == 100005 else files
            auth = words(0, 0, 0, 0, 0)
            message = words(xid, 0, 2, program, 3, proc, 1) + opaque(auth) + words(0, 0) + body
            if fragmented:
                stream.sendall(words(13) + message[:13])
                message = message[13:]
            stream.sendall(words(0x80000000 | len(message)) + message)
            marker, = struct.unpack(">I", exact(stream, 4))
            require(0x80000000 <= marker <= 0x80002000, marker)
            result = exact(stream, marker & 0x7fffffff)
            require(result[:24] == words(xid, 1, 0, 0, 0, accept), (proc, result[:24]))
            if not proc or accept:
                return result[24:]
            require(result[24:28] == words(status), (xid, proc, status, result[24:44]))
            return result[28:]

        require(rpc(0) == b"", "NULL")
        rpc(1, opaque(b"/"), 13, program=100005)
        root = rpc(1, opaque(b"/share"), program=100005, fragmented=True)[:20]
        require(root[:4] == words(16), root)
        require(rpc(1, root)[:4] == words(2), "GETATTR")
        rpc(1, opaque(bytes(16)), 70)
        rpc(1, opaque(b"x"), 10001)
        for name in (b"..", b"a/b", b"..\0x", b"/bin/sh"):
            rpc(3, root + opaque(name), 13)
        rpc(3, root + opaque(b"x" * 32), 63)
        rpc(3, root + opaque(b"missing"), 2)
        for proc in (18, 19, 20):
            require(rpc(proc, root)[:4] == words(1), proc)
        rpc(16, root + words(0, 0, 0, 0, 8), 10005)
        rpc(16, root + words(0, 1, 0, 0, 4096), 10003)
        args = root + opaque(b"record.bin")
        attrs = words(0, 0, 0, 0, 0, 0)
        payload = bytes(range(256)) * 16
        if writable:
            create = rpc(8, args + words(1) + attrs)
            require(create[:8] == words(1, 16), create[:8])
            handle = create[4:24]
            rpc(8, args + words(1) + attrs, 17)
            rpc(7, handle + words(0, 0, 5, 2) + opaque(b"oops"), 22)
            rpc(7, handle + words(0, 0, 4, 2) + opaque(b"oops") + words(1), 22)
            require(rpc(6, handle + words(0, 0, 8))[88:] == words(0, 1, 0), "malformed write")
            write = rpc(7, handle + words(0, 0, len(payload), 2) + opaque(payload), fragmented=True)
            require(write[-16:-8] == words(len(payload), 2), write[-16:])
            require(rpc(21, handle + words(0, 0, 0))[-8:] == write[-8:], "verifier")
            directory = rpc(9, root + opaque(b"sub") + attrs)[4:24]
            nested = directory + opaque(b"other")
            old = rpc(8, nested + words(1) + attrs)[4:24]
            rpc(13, root + opaque(b"sub"), 66)
            require(rpc(3, nested)[:20] == old, "failed removal preserves directory")
            renamed = root + opaque(b"moved")
            rpc(14, nested + renamed)
            require(rpc(3, renamed)[:20] == old, "rename identity")
            rpc(12, renamed)
            rpc(1, old, 70)
            rpc(13, root + opaque(b"sub"))
        else:
            handle = rpc(3, args)[:20]
            rpc(8, root + opaque(b"blocked") + words(1) + attrs, 30)
            rpc(7, handle + words(0, 0, 3, 2) + opaque(b"bad"), 30)
            rpc(12, args, 30)
        require(rpc(3, args)[:20] == handle, "LOOKUP")
        require(opaque(b"record.bin") in rpc(16, root + words(0, 0, 0, 0, 4096)), "READDIR")
        require(opaque(b"record.bin") in rpc(17, root + words(0, 0, 0, 0, 4096, 4096)), "READDIRPLUS")
        samples = []
        for _ in range(5):
            start = time.monotonic_ns()
            read = rpc(6, handle + words(0, 0, 4096))
            samples.append(time.monotonic_ns() - start)
            require(read[88:] == words(len(payload), 1) + opaque(payload), "READ")
        require(rpc(6, handle + words(0, 511, 3))[88:] == words(3, 0) + opaque(payload[511:514]), "offset")
        print("NFSv3", "writable" if writable else "read-only", xid, "RPC PASS read ns", samples, flush=True)


def check(folder, writable):
    """Use the same backing disk for a write boot followed by a read-only boot."""
    config = folder / "nfs.lua"
    template = (MINIOS / "xmake.config.lua").read_text()
    for key, value in (("nfs", "true"), ("nfs_write", str(writable).lower())):
        template = re.sub(rf"(\b{key}\s*=\s*)(true|false)", rf"\g<1>{value}", template)
    config.write_text(template)
    endpoint = port(socket.SOCK_STREAM)
    settings = ("ARCH=arm64", "SMP=1", f"BUILD={folder}", f"MODULE_CONFIG={config}",
                "NFS_BIND=127.0.0.1", f"NFS_PORT={endpoint}", f"UDP_PORT={port(socket.SOCK_DGRAM)}",
                f"TCP_PORT={port(socket.SOCK_STREAM)}")
    make(*settings, str(folder / "minios-data.raw"), "size-check")

    def verify(console):
        expect_arm64_boot(console, False)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"exec nfs\r")
        console.expect(b"exec nfs\r\nNFS /share ready\r\n")
        exercise(endpoint, writable)

    boot(settings, "run-system-command", 20, verify)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="minios-nfs-") as root:
        for writable in (True, False):
            check(Path(root).resolve(), writable)
