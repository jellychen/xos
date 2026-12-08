"""Verify mutual discovery from independent processes using the native test binary."""

import argparse
import asyncio
from contextlib import asynccontextmanager
from pathlib import Path
import shutil
import socket
import struct
import uuid


async def read_line(process):
    """Bound a peer's response time even if it stops processing commands."""
    line = await asyncio.wait_for(process.stdout.readline(), timeout=6)
    if not line:
        raise RuntimeError("Discovery subprocess exited before completing its command")
    return line.decode().rstrip()


async def reap(process):
    """Release the subprocess if it stops responding during shutdown."""
    try:
        return await asyncio.wait_for(process.wait(), timeout=4)
    except asyncio.TimeoutError:
        process.kill()
        await process.wait()
        raise


@asynccontextmanager
async def peer(binary, name):
    """Publish one peer in its own process and stop it through normal stdin EOF."""
    process = await asyncio.create_subprocess_exec(
        str(binary), "--peer", name,
        stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE,
    )
    try:
        banner = await read_line(process)
        if not banner.startswith("READY "):
            raise RuntimeError(f"Unexpected publication response: {banner}")
        yield process, banner.removeprefix("READY ")
    finally:
        process.stdin.close()
        if await reap(process):
            raise RuntimeError("Could not stop discovery peer cleanly")


async def scan(process):
    """Return a peer's device IDs and ports through its test-only control channel."""
    process.stdin.write(b"scan\n")
    await process.stdin.drain()
    devices = {}
    while (line := await read_line(process)) != "END":
        identity, port = line.split("\t")
        if identity in devices:
            raise RuntimeError(f"Duplicate discovery result: {identity}")
        devices[identity] = int(port)
    return devices


async def check_bonjour(binary, process, first_id, second_id):
    """Check both directions against the system responder, including a dotted label."""
    name = f"LanHello.Debug.{uuid.uuid4().hex[:10]}"
    registration = await asyncio.create_subprocess_exec(
        binary, "-R", name, "_lanhello._tcp", "local.", "36542",
        stdout=asyncio.subprocess.DEVNULL,
    )
    try:
        browse = await asyncio.create_subprocess_exec(
            binary, "-B", "_lanhello._tcp", "local.", stdout=asyncio.subprocess.PIPE,
        )
        try:
            for _ in range(2):
                devices = await scan(process)
                if devices.get(name.lower()) == 36542:
                    break
            else:
                raise RuntimeError("LanHello did not discover the dotted Bonjour instance")

            browse.terminate()
            output, _ = await asyncio.wait_for(browse.communicate(), timeout=4)
            if first_id.encode() not in output or second_id.encode() not in output:
                raise RuntimeError("System Bonjour did not discover both LanHello peers")

            resolver = await asyncio.create_subprocess_exec(
                binary, "-L", first_id, "_lanhello._tcp", "local.",
                stdout=asyncio.subprocess.PIPE,
            )
            try:
                async def wait_for_endpoint():
                    while True:
                        line = await read_line(resolver)
                        if f"lanhello-{first_id}.local.:36541" in line:
                            return

                await asyncio.wait_for(wait_for_endpoint(), timeout=6)
            finally:
                if resolver.returncode is None:
                    resolver.terminate()
                    await reap(resolver)
        finally:
            if browse.returncode is None:
                browse.kill()
                await reap(browse)
    finally:
        if registration.returncode is None:
            registration.terminate()
            await reap(registration)
    print("LanHello and Bonjour discovered each other")


def dns_name(name):
    """Encode the fixture's unescaped ASCII DNS labels."""
    return b"".join(bytes([len(label)]) + label.encode("ascii") for label in name.split(".")) + b"\0"


def dns_answer(owner, kind, payload):
    """Return a multicast response with one resource record and no additional records."""
    header = struct.pack("!6H", 0, 0x8400, 0, 1, 0, 0)
    record = struct.pack("!HHIH", kind, 1, 120, len(payload))
    return header + dns_name(owner) + record + payload


async def check_split_response(process):
    """Serve PTR, SRV and A separately, only after the corresponding multicast question."""
    group = ("224.0.0.251", 5353)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as route:
        route.connect(group)
        local_address = socket.inet_aton(route.getsockname()[0])

    service = "_lanhello._tcp.local"
    name = f"lanhello-split-{uuid.uuid4().hex[:12]}"
    instance = f"{name}.{service}"
    host = f"{name}.local"
    ptr = dns_answer(service, 12, dns_name(instance))
    srv = dns_answer(instance, 33, struct.pack("!3H", 0, 0, 36543) + dns_name(host))
    address = dns_answer(host, 1, local_address)
    answers = {
        dns_name(service) + struct.pack("!HH", 12, 1): ptr,
        dns_name(instance) + struct.pack("!HH", 33, 1): srv,
        dns_name(host) + struct.pack("!HH", 1, 1): address,
    }
    loop = asyncio.get_running_loop()

    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as responder:
        responder.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        if hasattr(socket, "SO_REUSEPORT"):
            responder.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
        responder.bind(("", group[1]))
        responder.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP,
                             socket.inet_aton(group[0]) + local_address)
        responder.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, local_address)
        responder.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 255)
        responder.setblocking(False)

        async def respond():
            while True:
                packet, _ = await loop.sock_recvfrom(responder, 9001)
                if len(packet) < 12 or packet[2] & 0x80:
                    continue
                answer = answers.get(packet[12:])
                if answer:
                    await loop.sock_sendto(responder, answer, group)

        task = asyncio.create_task(respond())
        try:
            devices = await scan(process)
            if devices.get(name) != 36543:
                raise RuntimeError("The scan did not resolve the PTR-only responder")
        finally:
            task.cancel()
            try:
                await task
            except asyncio.CancelledError:
                pass
    print("LanHello resolved a PTR-only responder through separate SRV and address queries")


async def check(args):
    """Exercise simultaneous bidirectional scans and optional system interoperability."""
    async with peer(args.binary, "LanHello process alpha") as (first, first_id):
        async with peer(args.other or args.binary, "LanHello process beta") as (second, second_id):
            for _ in range(3):
                left, right = await asyncio.gather(scan(first), scan(second))
                if left.get(second_id) != 36541 or first_id in left:
                    raise RuntimeError("First process did not find its peer and filter itself")
                if right.get(first_id) != 36541 or second_id in right:
                    raise RuntimeError("Second process did not find its peer and filter itself")
            print("Cross-process simultaneous discovery passed in three rounds")
            if args.split:
                await check_split_response(first)
            if args.bonjour:
                binary = shutil.which("dns-sd")
                if not binary:
                    raise RuntimeError("The system dns-sd utility is required for --bonjour")
                await check_bonjour(binary, first, first_id, second_id)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--other", type=Path, help="test binary for the second process")
    parser.add_argument("--bonjour", action="store_true")
    parser.add_argument("--split", action="store_true", help="check responses that omit additional records")
    args = parser.parse_args()
    args.binary = args.binary.resolve()
    if args.other:
        args.other = args.other.resolve()
    asyncio.run(check(args))
