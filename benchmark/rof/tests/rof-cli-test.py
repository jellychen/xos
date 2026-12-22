"""Exercise the ROF command-line pack, list and dump entry points."""

from __future__ import annotations

from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def run_packer(tool: Path, *args: str | Path, status: int = 0) -> str:
    """Run one command and check its exact exit status."""
    result = subprocess.run(
        [tool, *args], capture_output=True, encoding="utf-8", errors="replace", timeout=20
    )
    assert result.returncode == status, (args, result.returncode, result.stdout, result.stderr)
    return result.stdout


def main(tool: Path) -> None:
    """Verify archive output, manifests, complete round trips and overwrite protection."""
    with TemporaryDirectory(prefix="rof-cli-") as scratch:
        root = Path(scratch)
        source = root / "parent directory" / "b"
        nested = source / "数据"
        (nested / "empty").mkdir(parents=True)
        payload = b"archive fixture\n" * 60000
        (nested / "payload.dat").write_bytes(payload)
        (source / "zero").touch()

        # Pass the source with a trailing separator. Its contents belong directly at the root.
        run_packer(tool, "pack", f"{source}/", "--compress")
        packed = source.with_suffix(".rof")
        raw = root / "raw.rof"
        run_packer(tool, source, raw, "--no-compress")
        assert packed.stat().st_size < raw.stat().st_size
        expected = [
            "file\t0\traw\tzero",
            "dir\t-\t-\t数据",
            "dir\t-\t-\t数据/empty",
            f"file\t{len(payload)}\tzlib\t数据/payload.dat",
        ]
        assert run_packer(tool, "list", packed).splitlines() == expected
        assert run_packer(tool, "list", packed, "数据").splitlines() == expected[-2:]
        assert run_packer(tool, "list", packed, "/数据").splitlines() == expected[-2:]
        assert run_packer(tool, "list", packed, "/").splitlines() == expected
        expected_raw = expected[:-1] + [expected[-1].replace("\tzlib\t", "\traw\t")]
        assert run_packer(tool, "list", raw).splitlines() == expected_raw

        if sys.platform == "win32":
            # Win32 trims trailing dots and spaces, potentially replacing a different file.
            sentinel = root / "keep.rof"
            sentinel.write_bytes(b"unchanged")
            for suffix in (".", " "):
                run_packer(tool, "pack", source, str(sentinel) + suffix, status=1)
                assert sentinel.read_bytes() == b"unchanged"
                run_packer(tool, "dump", packed, root / ("trimmed" + suffix), status=1)
                assert not (root / "trimmed").exists()

        for archive, destination in ((packed, root / "restored"), (raw, root / "raw")):
            if archive == raw:
                run_packer(tool, "dump", archive)
            else:
                run_packer(tool, "dump", archive, destination)
            assert (destination / "数据" / "payload.dat").read_bytes() == payload
            assert (destination / "数据" / "empty").is_dir()
            assert (destination / "zero").stat().st_size == 0
            (destination / "keep").write_bytes(b"unchanged")
            run_packer(tool, "dump", archive, destination, status=1)
            assert (destination / "keep").read_bytes() == b"unchanged"

        corrupted = root / "corrupt.rof"
        corrupted.write_bytes(packed.read_bytes()[:-1])
        rejected = root / "rejected"
        run_packer(tool, "dump", corrupted, rejected, status=1)
        assert not rejected.exists()
        run_packer(tool, "pack", source, "--compress", "--no-compress", status=2)


if __name__ == "__main__":
    packer = Path(sys.argv[1]).resolve()
    if sys.argv[2:] == ["unsupported"]:
        assert "Usage:" in run_packer(packer, "--help")
        with TemporaryDirectory(prefix="rof-unsupported-") as directory:
            for command in ("pack", "list", "dump"):
                result = subprocess.run(
                    [packer, command, "missing"], cwd=directory, capture_output=True,
                    text=True, timeout=20,
                )
                assert result.returncode == 1 and result.stderr.strip() == "rof-pack: unsupported"
                assert not any(Path(directory).iterdir())
    else:
        main(packer)
