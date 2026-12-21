"""Check bank ownership, driver messages, invalid images and code revocation in QEMU."""

import argparse
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

from smoke import MINIOS, PROMPT, boot, make


def read_seconds(console):
    """Require a real PL031 register read, not just a successful RPC."""
    command = b"driver call pl031 0 0"
    console.send(command + b"\r")
    console.expect(command + b"\r\n")
    value = int(console.line())
    console.expect(PROMPT)
    if abs(value - time.time()) > 300:
        raise AssertionError(f"unexpected PL031 time {value}")


def dynamic(console, cores, invalid):
    """Repeat the full code lifecycle, checking errors before and after every binding."""
    console.expect(b"MiniOS arm64\r\n" + PROMPT)
    fail = b"driver error\r\n"
    ok = b"ok\r\n"
    for name in [*invalid, "unknown.drv", "sh", "clock"]:
        console.command(b"driver insert " + name.encode(), fail)
    console.command(b"driver insert clock.drv", ok)
    console.command(b"drivers", b"pl031 dynamic 0\r\nboard-reg loaded 1\r\n")
    console.command(b"driver call pl031 0 0", fail)
    console.command(b"driver unload board-reg", ok)
    console.command(b"drivers", b"pl031 dynamic 1\r\nboard-reg unloaded\r\n")
    console.command(b"driver insert clock.drv", fail)
    console.command(b"driver unload invalid", fail)
    for request in (b"1 0", b"0 -1", b"0 4294967296", b"0 0 0", b"0"):
        console.command(b"driver call pl031 " + request, fail)
    read_seconds(console)
    console.command(b"driver unload pl031", ok)
    console.command(b"driver unload pl031", fail)
    timings = []
    for _ in range(20):
        start = time.monotonic_ns()
        console.command(b"driver insert clock.drv", ok)
        read_seconds(console)
        console.command(b"driver unload pl031", ok)
        timings.append(time.monotonic_ns() - start)
        console.command(b"driver call pl031 0 0", fail)
    console.command(b"driver load board-reg", ok)
    console.command(b"drivers", b"board-reg loaded 1\r\n")
    console.command(b"driver insert conflict.drv", fail)
    console.command(b"driver insert clock.drv", ok)
    console.command(b"driver unload pl031", ok)
    print(f"arm64 SMP={cores} insert/query/unload PASS ns {timings}", flush=True)


def check(root, prefix):
    """Use one build directory across module, built-in and imported configurations."""
    template = (MINIOS / "xmake.config.lua").read_text()
    config = root / "modules.lua"
    config.write_text(re.sub(r"(\bdriver_modules\s*=\s*)false", r"\1true", template))
    base = [f"BUILD={root}", "ARCH=arm64"]
    settings = [*base, f"MODULE_CONFIG={config}"]
    make(*settings, "all")
    folder = root / "arm64"
    code = (folder / "clock.drv").read_bytes()
    bad = {"tiny.drv": code[:4], "size.drv": code[:-4], "huge.drv": code + bytes(4096),
           "name.drv": code[:16] + b"x" * 32 + code[48:]}
    for offset, name in enumerate(("header", "version", "machine", "length")):
        item = bytearray(code)
        item[offset * 4] ^= 1
        bad[name + ".drv"] = item
    image = root / "with-tests.img"
    pack = [sys.executable, MINIOS / "tools/pack-system.py", image, "--base", folder / "system.img"]
    conflict = code[:16] + b"board-reg".ljust(32, b"\0") + code[48:]
    for name, contents in {**bad, "conflict.drv": conflict}.items():
        (root / name).write_bytes(contents)
        pack.extend(("--file", name, root / name))
    subprocess.run(pack, check=True)
    print("arm64 module bytes", len(code), "kernel + volume bytes",
          (folder / "minios.elf").stat().st_size + (folder / "system.img").stat().st_size)
    for cores in (1, 4, 8):
        boot([*settings, f"SMP={cores}", f"SYSTEM_IMAGE={image}"], "run-command", 30,
             lambda console: dynamic(console, cores, bad))

    def builtin(console):
        console.expect(b"MiniOS arm64\r\n" + PROMPT)
        console.command(b"driver insert clock.drv", b"driver error\r\n")
        console.command(b"driver unload board-reg", b"ok\r\n")
        read_seconds(console)
        console.command(b"driver unload pl031", b"ok\r\n")
        console.command(b"driver call pl031 0 0", b"driver error\r\n")
        console.command(b"driver load pl031", b"ok\r\n")
        read_seconds(console)

    settings = [*base, "DRIVER_SOURCE=drivers/examples/clock.cc"]
    make(*settings, "all")
    boot(settings, "run-command", 30, builtin)
    print("arm64 built-in C++20 and module switch off PASS", flush=True)

    # Reuse the local C port, changing its identity to avoid colliding with the board driver.
    source = root / "alternate.c"
    sample = (MINIOS / "drivers/ported/board-reg.c").read_text()
    source.write_text(sample.replace("<driver/", f"<{prefix}/").replace("MiniOSReadBoard", "AlternateRead")
                      .replace('"board-reg"', '"alternate"'))

    def imported(console):
        console.expect(b"MiniOS arm64\r\n" + PROMPT)
        console.command(b"driver unload board-reg", b"ok\r\n")
        console.command(b"drivers", b"board-reg unloaded\r\nalternate loaded 1\r\n")
        console.command(b"driver unload alternate", b"ok\r\n")
        console.command(b"driver load board-reg", b"ok\r\n")
        console.command(b"drivers", b"board-reg loaded 1\r\nalternate unloaded\r\n")

    settings = [*base, f"DRIVER_SOURCE={source}", f"DRIVER_PREFIX={prefix}"]
    make(*settings, "all")
    boot(settings, "run-command", 30, imported)
    print("arm64 C source with virtual include prefix PASS", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prefix", default="vendor")
    options = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        check(Path(directory), options.prefix)
