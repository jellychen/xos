#!/usr/bin/env python3
"""Boot the large static interpreter profile separately from the 8 MiB kernel tests."""
import argparse
import hashlib
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

from smoke import MINIOS, PROMPT, boot, expect_arm64_boot, make


def check(executable, build, memory, output=None):
    config = build / "python.lua"
    template = (MINIOS / "xmake.config.lua").read_text()
    config.write_text(re.sub(r"(\bpython\s*=\s*)false", r"\1true", template))
    settings = ("ARCH=arm64", f"BUILD={build}", f"MODULE_CONFIG={config}",
                f"PYTHON_ELF={executable}", f"MEMORY={memory}")
    make(*settings, "all")
    root = build / "arm64"
    fixtures = Path(__file__).with_name("python-fixtures")
    image = root / "interpreter.img"
    subprocess.run([sys.executable, MINIOS / "tools" / "pack-system.py", image,
                    "--capacity", "0x600000", "--base", root / "system.img",
                    "--file", "verify.py", fixtures / "verify_cpython.py",
                    "--file", "minios_math.py", fixtures / "minios_math.py"], check=True)
    settings += (f"SYSTEM_IMAGE={image}",)
    make(*settings, "size-check")
    for path in (executable, root / "minios.elf", image):
        print(path.name, path.stat().st_size, hashlib.sha256(path.read_bytes()).hexdigest(), flush=True)
    for cores in (1, 4):
        def verify(console):
            expect_arm64_boot(console, False)
            samples = []
            for _ in range(5):
                console.send(b"sh\r")
                console.expect(b"sh\r\nsh$ ")
                start = time.monotonic_ns()
                console.send(b"exec python /bin/verify.py\r")
                console.expect(b"exec python /bin/verify.py\r\nCPython import, thread and files OK\r\n")
                console.expect(b"posix: status 0, timer preemptions ")
                console.line()
                console.expect(PROMPT)
                samples.append(time.monotonic_ns()-start)
            print(f"arm64 SMP={cores} cpython ns {samples}", flush=True)
        boot((*settings, f"SMP={cores}"), "run-command", 20, verify)
    if output:
        output.mkdir(parents=True, exist_ok=True)
        for path in (root / "minios.elf", image):
            shutil.copyfile(path, output / path.name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--memory", default="64M")
    parser.add_argument("--output", type=Path, help="Keep the verified kernel and boot volume")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="minios-interpreter-") as work:
        check(args.elf.resolve(), Path(work), args.memory, args.output)
