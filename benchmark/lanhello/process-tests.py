"""Verify mutual discovery from independent processes using the native test binary."""

import argparse
import asyncio
from contextlib import asynccontextmanager
from pathlib import Path
import shutil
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
    args = parser.parse_args()
    args.binary = args.binary.resolve()
    if args.other:
        args.other = args.other.resolve()
    asyncio.run(check(args))
