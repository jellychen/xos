"""Prove that the compaction oracle rejects equal-length, one-bit errors on real recoveries."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    """Fail unless each bad reference is rejected by its intended byte comparison."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program", type=Path)
    args = parser.parse_args()
    binary = args.program.resolve(strict=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith("STRATA_COMPACT_")}
    print("control,expected,observed")
    for mode, variable in (("correct", None), ("live", "replacement"), ("history", "original")):
        with tempfile.TemporaryDirectory(prefix="strata-controls-") as root:
            extra = {"STRATA_COMPACT_CONTROL": mode} if variable else {}
            result = subprocess.run([binary, "1", "914013"], cwd=root, env={**env, **extra},
                                    text=True, capture_output=True, timeout=60)
            if not variable:
                if result.returncode or "0,direct," not in result.stdout:
                    raise RuntimeError(result.stderr)
                print("correct,accept,accept")
            else:
                check = f"check=bytes == {variable}"
                if result.returncode != 2 or check not in result.stderr:
                    raise RuntimeError((mode, result.returncode, result.stderr))
                print(f"{mode},reject,{check}")


if __name__ == "__main__":
    main()
