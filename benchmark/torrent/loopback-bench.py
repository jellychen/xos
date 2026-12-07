"""Measure a verified BitTorrent download with controlled peer delay and failure injection."""

from __future__ import annotations

import argparse
import collections
import concurrent.futures
import hashlib
from pathlib import Path
import select
import socket
import statistics
import struct
import subprocess
import tempfile
import time

BLOCK = 16 * 1024
PEER_ID = b"-XO0001-123456789012"


def read_exact(connection: socket.socket, size: int) -> bytes:
    """Read a full handshake, including data split across TCP packets."""
    received = bytearray()
    while len(received) < size:
        block = connection.recv(size - len(received))
        if not block:
            raise EOFError("Peer closed during its handshake")
        received.extend(block)
    return bytes(received)


def frame(kind: int, body: bytes = b"") -> bytes:
    """Encode one length-prefixed peer message."""
    return struct.pack("!IB", len(body) + 1, kind) + body


def messages(buffer: bytearray):
    """Yield complete messages and retain any incomplete tail for the next read."""
    position = 0
    while len(buffer) - position >= 4:
        size, = struct.unpack_from("!I", buffer, position)
        end = position + 4 + size
        if end > len(buffer):
            break
        yield bytes(buffer[position + 4 : end])
        position = end
    del buffer[:position]


def serve(
    listener: socket.socket, info_hash: bytes, data: bytes, delay: float,
    weak: bool, gap: float, legacy: bool,
) -> None:
    """Serve queued blocks after the configured delay and validate the client's request behavior."""
    piece_count = len(data) // BLOCK
    availability = bytearray((piece_count + 7) // 8)
    for index in range(piece_count):
        availability[index // 8] |= 128 >> (index % 8)
    limit = 32 if legacy else (16 if weak else 256)
    consecutive_connections = 2 if weak else 1
    delivered = set()
    disconnects = chokes = 0
    for number in range(consecutive_connections):
        connection, _ = listener.accept()
        with connection:
            connection.settimeout(15)
            connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            hello = read_exact(connection, 68)
            if hello[28:48] != info_hash:
                raise RuntimeError("Incorrect info hash")
            if legacy:
                reply = hello[:20] + bytes(8) + hello[28:48]
                extension = b""
            else:
                reply = hello[:48]
                offer = b"\0d1:mde4:reqqi" + str(limit).encode() + b"ee"
                extension = frame(20, offer)
            connection.sendall(reply + PEER_ID + frame(5, availability) + extension + frame(1))
            pending = collections.deque()
            buffer = bytearray()
            blocked_until = None
            stage_replies = 0
            while True:
                now = time.monotonic()
                if blocked_until is not None and now >= blocked_until:
                    connection.sendall(frame(1))
                    blocked_until = None
                deadlines = [pending[0][0]] if pending else []
                if blocked_until is not None:
                    deadlines.append(blocked_until)
                timeout = max(0, min(deadlines) - now) if deadlines else 15
                if select.select([connection], [], [], timeout)[0]:
                    try:
                        incoming = connection.recv(65536)
                    except ConnectionResetError:
                        if len(delivered) != piece_count:
                            raise
                        break
                    if not incoming:
                        break
                    buffer.extend(incoming)
                    for message in messages(buffer):
                        if len(message) != 13 or message[0] != 6:
                            continue
                        if blocked_until is not None:
                            continue
                        index, offset, length = struct.unpack_from("!III", message, 1)
                        if index in delivered or index >= piece_count or offset != 0 or length != BLOCK:
                            raise RuntimeError(f"Unexpected request or redownload of piece {index}")
                        pending.append((time.monotonic() + delay, index))
                    if len(pending) > limit:
                        raise RuntimeError("Client exceeded the advertised request queue")
                now = time.monotonic()
                ready = []
                while pending and pending[0][0] <= now:
                    ready.append(pending.popleft()[1])
                if weak:
                    ready.reverse()
                replies = []
                for index in ready:
                    start = index * BLOCK
                    reply = frame(7, struct.pack("!II", index, 0) + data[start : start + BLOCK])
                    if weak and number == 1 and chokes and gap:
                        connection.sendall(reply[:20])
                        time.sleep(gap)
                        connection.sendall(reply[20:])
                        gap = 0
                    else:
                        replies.append(reply)
                    delivered.add(index)
                    stage_replies += 1

                    if weak and number == 0 and stage_replies == 4:
                        connection.sendall(b"".join(replies))
                        connection.shutdown(socket.SHUT_WR)
                        disconnects += 1
                        break
                    if weak and number == 1 and chokes == 0 and stage_replies == 5:
                        replies.append(frame(0))
                        blocked_until = time.monotonic() + 0.2
                        pending.clear()
                        chokes += 1
                        break
                else:
                    if replies:
                        if weak and len(delivered) < piece_count:
                            replies.insert(1, replies[0])
                        connection.sendall(b"".join(replies))
                    continue
                if weak and number == 0 and disconnects:
                    break
                connection.sendall(b"".join(replies))
    if len(delivered) != piece_count or (weak and (disconnects != 1 or chokes != 1)):
        raise RuntimeError("Download finished without exercising the full fixture")


def measure(
    driver: Path, data: bytes, delay: float, weak: bool, gap: float, legacy: bool
) -> float:
    """Run one client against the fixture and verify that every byte reached disk."""
    count = len(data) // BLOCK
    pieces = b"".join(hashlib.sha1(data[i * BLOCK : (i + 1) * BLOCK]).digest() for i in range(count))
    info = (
        f"d6:lengthi{len(data)}e4:name11:payload.bin12:piece lengthi{BLOCK}e6:pieces"
        f"{len(pieces)}:"
    ).encode() + pieces + b"e"
    with tempfile.TemporaryDirectory(prefix="torrent-loopback-") as root:
        target = Path(root)
        metainfo = target / "fixture.torrent"
        metainfo.write_bytes(b"d4:info" + info + b"e")
        with socket.socket() as listener, concurrent.futures.ThreadPoolExecutor(max_workers=1) as pool:
            listener.bind(("127.0.0.1", 0))
            listener.listen(2)
            listener.settimeout(10)
            server = pool.submit(
                serve, listener, hashlib.sha1(info).digest(), data, delay, weak, gap, legacy,
            )
            command = [str(driver), str(metainfo), str(target), str(listener.getsockname()[1])]
            with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) as client:
                deadline = time.monotonic() + 250
                try:
                    while True:
                        try:
                            stdout, stderr = client.communicate(timeout=0.1)
                            break
                        except subprocess.TimeoutExpired:
                            if server.done():
                                server.result()
                            if time.monotonic() >= deadline:
                                raise RuntimeError("The benchmark client timed out")
                except BaseException:
                    client.kill()
                    raise
                if client.returncode:
                    if server.done():
                        server.result()
                    raise RuntimeError(stderr.strip() or f"Client exited with {client.returncode}")
            server.result(timeout=20)
        if (target / "payload.bin").read_bytes() != data:
            raise RuntimeError("Downloaded payload differs from the fixture")
        return float(stdout.strip())


def main() -> None:
    """Run repeatable throughput comparisons or a bounded weak-network regression."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("driver", type=Path, help="Path to the torrent_bench executable")
    parser.add_argument("--baseline", type=Path, help="Optional older executable built with the same driver")
    parser.add_argument("--mib", type=int, default=32)
    parser.add_argument("--delay-ms", type=float, default=40)
    parser.add_argument("--repeat", type=int, default=1)
    parser.add_argument("--weak", action="store_true", help="Inject reordering, duplicate blocks, EOF, and choke")
    parser.add_argument("--legacy", action="store_true", help="Use a peer without extension support")
    parser.add_argument("--slow-frame-gap", type=float, default=0, help="Pause within one frame in weak mode")
    args = parser.parse_args()
    if not 1 <= args.mib <= 128 or args.repeat < 1 or args.delay_ms < 0:
        parser.error("use 1–128 MiB, a positive repeat count, and a nonnegative delay")
    if not 0 <= args.slow_frame_gap <= 12 or (args.slow_frame_gap and not args.weak):
        parser.error("the frame gap requires --weak and must be between zero and twelve seconds")

    data = hashlib.shake_256(b"xos torrent loopback fixture").digest(args.mib * 1024 * 1024)
    averages = []
    for label, binary in (("baseline", args.baseline), ("current", args.driver)):
        if binary is None:
            continue
        times = [
            measure(binary.resolve(), data, args.delay_ms / 1000, args.weak,
                    args.slow_frame_gap, args.legacy)
            for _ in range(args.repeat)
        ]
        median = statistics.median(times)
        averages.append(median)
        print(f"{label}: {args.mib} MiB, {args.delay_ms:g} ms delay, "
              f"{median:.4f} s median, {args.mib / median:.2f} MiB/s")
    if len(averages) == 2:
        print(f"Speedup: {averages[0] / averages[1]:.2f}x")


if __name__ == "__main__":
    main()
