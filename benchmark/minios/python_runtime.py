"""QEMU acceptance case for a real static MicroPython Unix executable."""

from pathlib import Path
import subprocess
import sys


def check_micropython(make, boot, settings, timeout, build, minios, executable):
    """Run source code in EL0 and return the image for additional desktop tests."""
    root = Path(build) / "arm64"
    image = root / "python-test-system.img"
    fixtures = Path(__file__).with_name("python-fixtures")
    subprocess.run(
        [sys.executable, str(minios / "tools" / "pack-system.py"), str(image),
         "--base", str(root / "system.img"), "--compat-elf", "micropython", str(executable),
         "--file", "verify_python.py", str(fixtures / "verify_python.py"),
         "--file", "minios_math.py", str(fixtures / "minios_math.py")],
        check=True,
    )

    def check(console):
        console.expect(b"MiniOS arm64\r\nmini> ")
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")

        def command(line, output):
            console.send(line + b"\r")
            console.expect(line + b"\r\n" + output + b"sh$ ")

        command(b'micropython -X heapsize=64K -c "print(6 * 7)"', b"42\r\n")
        command(b"micropython -X heapsize=64K /bin/verify_python.py",
                b"python script, module and files: 285\r\n")
        command(b"cat /python-result", b"MiniOS Python\r\n")

    custom = (*settings, "SMP=1", f"SYSTEM_IMAGE={image}", f"DISK={Path(build) / 'smoke-data.raw'}")
    boot(custom, "run-command", timeout, check)
    make(*custom, "size-check")
    print("arm64 MicroPython ELF, script import and POSIX files: PASS", flush=True)
    return image
