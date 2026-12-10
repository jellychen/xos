"""Verify both Win32 presenters and automatic selection against the same HWND lifecycle."""

import argparse
from pathlib import Path
import subprocess
import tempfile


def verify(executable, backend, directory, expected):
    """Require the selected driver to present and preserve the retained scene through reattachment."""
    result = subprocess.run(
        [str(executable), f"--backend={backend}", f"--angle-dir={directory}"],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=90, check=False,
    )
    marker = f"NXR_SURFACE_SMOKE_PASSED backend={expected} "
    if result.returncode or marker not in result.stdout:
        raise RuntimeError(f"{backend} window expected {expected}\n{result.stdout}")
    print(result.stdout.strip(), flush=True)


def main():
    """Run explicit drivers first, then exercise automatic selection with and without ANGLE."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--angle-dir", type=Path, required=True)
    args = parser.parse_args()
    executable = args.executable.resolve(strict=True)
    directory = args.angle_dir.resolve(strict=True)
    verify(executable, "gles", directory, "gles")
    verify(executable, "vulkan", directory, "vulkan")
    verify(executable, "auto", directory, "gles")
    with tempfile.TemporaryDirectory() as empty:
        verify(executable, "auto", empty, "vulkan")


if __name__ == "__main__":
    main()
