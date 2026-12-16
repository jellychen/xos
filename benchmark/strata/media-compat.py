"""Verify both writer/reader directions using independent Strata media binaries."""

import argparse
import csv
import os
from pathlib import Path
import runpy
import subprocess
import tempfile


def main():
    """Import, close and export every regular file with the other build."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("corpus", type=Path)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    root = args.corpus.resolve(strict=True)
    binaries = {"before": args.before.resolve(strict=True), "after": args.after.resolve(strict=True)}
    compare = runpy.run_path(str(Path(__file__).with_name("compare-media.py")))
    with (root / "manifest.csv").open() as stream:
        entries = list(csv.DictReader(stream))
    env = {k: v for k, v in os.environ.items() if not k.startswith(("MEDIA_", "STRATA_"))}
    env["STRATA_TEST_WORKSPACES"] = "1"
    with args.output.open("x", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("kind writer reader files bytes length allocated payload metadata log "
                         "reusable verified").split())
        for kind in ("image", "audio", "video"):
            expected = {r["name"]: r for r in entries if r["kind"] == kind}
            total = sum(int(r["bytes"]) for r in expected.values())
            for origin, destination in (("before", "after"), ("after", "before")):
                with tempfile.TemporaryDirectory(dir=root.parent) as folder:
                    work = Path(folder)
                    volume = work / "volume"
                    target = work / "export"

                    def execute(engine, mode, path):
                        """Bound each child and fail on the first incomplete command."""
                        return subprocess.check_output([binaries[engine], mode, volume, path],
                                                       cwd=work, env={**env, "TMPDIR": folder},
                                                       text=True, timeout=1200)

                    execute(origin, "import", root / kind)
                    size = volume.stat()
                    usage = list(map(int, execute(origin, "usage", "-").split()))
                    if not expected or len(usage) != 4:
                        raise ValueError((kind, usage))
                    execute(destination, "export", target)
                    compare["verify"](target, expected)
                    writer.writerow([kind, origin, destination, len(expected), total, size.st_size,
                                     size.st_blocks * 512, *usage, "pass"])
                    stream.flush()


if __name__ == "__main__":
    main()
