"""Expose only the public platform compatibility headers under a source-selected prefix."""

import json
from pathlib import Path
import re
import sys


def main():
    """Generate a Clang virtual include directory without changing the imported source."""
    prefix, output = sys.argv[1:]
    if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_-]*", prefix):
        raise SystemExit("DRIVER_PREFIX must be a single include directory name")
    target = Path(output).absolute()
    public = Path(__file__).resolve().parents[1] / "compat/driver/include/driver"
    entries = [{"type": "file", "name": path.name, "external-contents": str(path)}
               for path in sorted(public.glob("*.h"))]
    root = {"type": "directory", "name": str(target.parent / "headers" / prefix),
            "contents": entries}
    target.write_text(json.dumps({"version": 0, "roots": [root]}))


if __name__ == "__main__":
    main()
