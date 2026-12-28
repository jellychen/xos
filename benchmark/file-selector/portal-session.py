"""Exercise a private session socket with no interaction with the user's real desktop."""

import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile


def pad(data, boundary):
    """Complete a field up to the next wire boundary."""
    return data + bytes(-len(data) % boundary)


def word(value):
    """Use big-endian replies to verify independent sender byte order."""
    return struct.pack(">I", value)


def text(value):
    """Encode a D-Bus string or object path."""
    encoded = value.encode()
    return word(len(encoded)) + encoded + b"\0"


def signature(value):
    """Encode a short type sequence."""
    return bytes([len(value)]) + value.encode() + b"\0"


def message(serial, types="", body=b"", path=""):
    """Build a method return or a directed response signal."""
    fields = b"\7" + signature("s") + text(":1.36")
    if path:
        for tag, kind, value in [(1, "o", path), (2, "s", "org.freedesktop.portal.Request"),
                                 (3, "s", "Response")]:
            fields = pad(fields, 8) + bytes([tag]) + signature(kind) + text(value)
    else:
        fields = pad(fields, 8) + b"\5" + signature("u") + word(serial)
    if types:
        fields = pad(fields, 8) + b"\10" + signature("g") + signature(types)
    return (b"B" + bytes([4 if path else 2, 0, 1]) + word(len(body)) + word(serial + 8)
            + word(len(fields)) + pad(fields, 8) + body)


def receive(stream, serial, method):
    """Read one complete request and verify its serial, member and field alignment."""
    magic, size, number, fields = struct.unpack("<4sIII", stream.read(16))
    assert magic == b"l\1\0\1" and number == serial
    header = stream.read((fields + 7) & ~7)
    assert method.encode() + b"\0" in header
    body = stream.read(size)
    assert len(body) == size
    return body


def verify_options(body, scenario):
    """Verify nested array sizes, signature tags and padding on the wire."""
    def number(value):
        return struct.pack("<I", value)

    def string(value):
        data = value.encode()
        return number(len(data)) + data + b"\0"

    def array(prefix, data):
        return pad(pad(prefix, 4) + number(len(data)), 8) + data

    def key(name, kind):
        return pad(string(name) + signature(kind), 4)

    multiple = scenario not in ("cancel", "folder")
    args = pad(string(""), 4) + string("选择" if multiple else "")
    options = key("handle_token", "s") + string("xos")
    if multiple:
        options = pad(options, 8) + key("multiple", "b") + number(1)
        options = pad(options, 8) + key("current_folder", "ay") + number(5) + b"/tmp\0"
        patterns = pad(number(0) + string("*.[tT][aA][rR].[gG][zZ]"), 8)
        patterns += number(0) + string("*.[pP][nN][gG]")
        filters = array(string("*.Tar.gz, *.PNG"), patterns)
        options = pad(options, 8) + array(key("filters", "a(sa(us))"), filters)
    elif scenario == "folder":
        options = pad(options, 8) + key("directory", "b") + number(1)
    assert body == array(args, options)


def exercise(connection, scenario):
    """Provide session registration, the chooser version and a selected set of local URIs."""
    connection.settimeout(5)
    stream = connection.makefile("rb")
    assert stream.readline() == b"\0AUTH EXTERNAL " + str(os.geteuid()).encode().hex().encode() + b"\r\n"
    connection.sendall(b"OK " + b"1" * 32 + b"\r\n")
    assert stream.readline() == b"BEGIN\r\n"
    assert not receive(stream, 1, "Hello")
    connection.sendall(message(1, "s", text(":1.123")))
    for number, rule in [(2, b"NameOwnerChanged"), (3, b"Response")]:
        assert rule in receive(stream, number, "AddMatch")
        connection.sendall(message(number))
    assert b"version\0" in receive(stream, 4, "Get")
    version = 2 if scenario == "old" else 4
    connection.sendall(message(4, "v", pad(signature("u"), 4) + word(version)))
    if scenario == "old":
        assert stream.read(1) == b""
        return

    body = receive(stream, 5, "OpenFile")
    verify_options(body, scenario)
    uris = ["file:///tmp/a%20b+.PNG", "file://localhost/tmp/%E7%8C%AB.tar.gz"]
    if scenario == "folder":
        uris = ["file:///tmp/folder"]
    elif scenario == "cancel":
        uris = []
    elif scenario == "bad":
        uris[-1] = "file:///tmp/test%00.png"

    handle = "/org/freedesktop/portal/desktop/request/1_123/xos"
    accepted = message(5, "o", text(handle))
    if scenario == "disconnect":
        connection.sendall(accepted)
        return

    # Include an optional choices entry before the URI array to exercise dictionary traversal.
    items = b""
    for uri in uris:
        items = pad(items, 4) + text(uri)
    choices = pad(pad(text("choices") + signature("a(ss)"), 4) + word(0), 8)
    entries = choices + pad(text("uris") + signature("as"), 4) + word(len(items)) + items
    response = word(int(scenario == "cancel")) + word(len(entries)) + entries
    signal = message(6, "ua{sv}", response, handle)
    if scenario == "early":
        connection.sendall(signal + accepted)
    else:
        connection.sendall(accepted + message(7, "ua{sv}", response, "/other") + signal)


def run(binary, scenario):
    """Keep socket names short even when the macOS temporary directory is deeply nested."""
    with tempfile.TemporaryDirectory(dir="/tmp") as directory, socket.socket(socket.AF_UNIX) as server:
        address = str(Path(directory) / "session bus")
        server.bind(address)
        server.listen()
        server.settimeout(5)
        env = dict(os.environ, DBUS_SESSION_BUS_ADDRESS="unix:path=" + address.replace(" ", "%20"))
        with subprocess.Popen([binary, scenario], env=env) as client:
            try:
                connection, _ = server.accept()
                with connection:
                    exercise(connection, scenario)
                assert client.wait(timeout=5) == 0, scenario
            finally:
                if client.poll() is None:
                    client.kill()


if __name__ == "__main__":
    for case in ("files", "early", "folder", "old", "cancel", "bad", "disconnect"):
        run(sys.argv[1], case)
