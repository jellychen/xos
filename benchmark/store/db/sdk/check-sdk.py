"""Install, relocate, and test the SQLite ORM SDK in a disposable prefix."""

from __future__ import annotations

from pathlib import Path
import os
import subprocess
from tempfile import TemporaryDirectory


def main() -> None:
    """Build a separate CMake consumer and verify SDK uninstall."""
    root = Path(__file__).resolve().parent
    with TemporaryDirectory(prefix="store-db-sdk-", dir=os.environ.get("NXR_TEST_RUN_DIR")) as work:
        scratch = Path(work)
        prefix = scratch / "original prefix"
        moved = scratch / "relocated prefix"
        consumer = scratch / "consumer"

        subprocess.run(["xmake", "build", "store_db"], check=True)
        subprocess.run(["xmake", "install", "-o", str(prefix), "store_db"], check=True)
        prefix.rename(moved)
        subprocess.run(
            ["cmake", "-S", str(root), "-B", str(consumer), f"-DCMAKE_PREFIX_PATH={moved}",
             "-DCMAKE_BUILD_TYPE=Release"],
            check=True,
        )
        subprocess.run(["cmake", "--build", str(consumer), "--config", "Release"], check=True)
        subprocess.run(
            ["ctest", "--test-dir", str(consumer), "-C", "Release", "--output-on-failure"],
            check=True,
        )

        subprocess.run(
            ["xmake", "uninstall", f"--installdir={moved}", "store_db"], check=True
        )
        remaining = sorted(str(path.relative_to(moved)) for path in moved.rglob("*") if path.is_file())
        if remaining:
            raise RuntimeError(f"Uninstall left SDK files: {', '.join(remaining)}")


if __name__ == "__main__":
    main()
