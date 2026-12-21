"""Build a fresh QEMU bundle and validate its extracted kernels and launcher."""

from hashlib import sha256
from pathlib import Path
import subprocess
import sys
import tempfile
from zipfile import ZipFile

from smoke import Console, MINIOS, PROMPT, check_console, make


def verify(build):
    """Check every archived file and run the normal console tests from another directory."""
    subprocess.run([sys.executable, MINIOS / "tools/pack-kernels.py", "--build", build],
                   check=True)
    with ZipFile(build / "minios-qemu.zip") as archive:
        archive.extractall(build)
    root = build / "minios-qemu"
    expected = {item for item in root.rglob("*") if item.is_file()}
    expected.remove(root / "SHA256SUMS")
    for line in (root / "SHA256SUMS").read_text().splitlines():
        digest, name = line.split("  ", 1)
        item = root / name
        expected.remove(item)
        if sha256(item.read_bytes()).hexdigest() != digest:
            raise AssertionError(name)
    if expected:
        raise AssertionError(expected)

    for arch in [*make("list-archs", capture=True).split(), "armv6-192k"]:
        with subprocess.Popen(["sh", root / "run.sh", arch], cwd=build,
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
            try:
                console = Console(process, 30)
                if arch == "armv6-192k":
                    console.expect(b"MiniOS armv6\r\n" + PROMPT)
                    console.command(b"run hello", b"hello from armv6 user mode\r\nuser: status 0\r\n")
                else:
                    check_console(console, arch, build)
            finally:
                process.terminate()
                process.wait(timeout=5)
        print(f"{arch} packaged kernel PASS", flush=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="minios-bundle-") as folder:
        verify(Path(folder).resolve())
