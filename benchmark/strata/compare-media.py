"""Compare committed libraries and real, byte-verified exports on the same media corpus."""

import argparse
import csv
import hashlib
import json
import os
import shutil
from pathlib import Path
import subprocess
import tempfile
from time import perf_counter, sleep


def allocation(path):
    """Include auxiliary files under the closed store in the host allocation."""
    return int(subprocess.check_output(["du", "-sk", path], text=True).split()[0]) * 1024


def verify(folder, expected):
    """Require a one-to-one match including the final partial block of every file."""
    names = sorted(path.name for path in folder.iterdir())
    if names != sorted(expected):
        raise ValueError(f"Wrong manifest in {folder}")
    for name in names:
        path = folder / name
        with path.open("rb") as stream:
            digest = hashlib.sha256()
            for block in iter(lambda: stream.read(1 << 20), b""):
                digest.update(block)
        if digest.hexdigest() != expected[name]["sha256"]:
            raise ValueError(f"Wrong bytes for {name}")


def measure(engine, args, source, expected, work):
    """Time separate processes including store creation, snapshot, close and reopen."""
    env = {k: v for k, v in os.environ.items() if not k.startswith(("LAYERFS_", "STRATA_TEST_"))}
    store, target = work / "store", work / "export"
    env.update(LAYERFS_ROOT=str(store), LAYERFS_CALLER="strata-test", STRATA_TEST_WORKSPACES="1")

    def layer(*commands):
        """Use a private LayerFS home and require a completed JSON reply."""
        return json.loads(subprocess.check_output(
            [args.layerfs, *commands, "--json"], cwd=work, env=env, text=True))

    def strata(command, folder):
        """Direct each native client to exactly one shared volume."""
        return subprocess.check_output([args.strata, command, store, folder],
                                       cwd=work, env=env, text=True)

    total = sum(int(row["bytes"]) for row in expected.values())
    start = perf_counter()
    if engine == "strata":
        strata("import", source)
    else:
        if not layer("store", "create", "shop")["ok"]:
            raise ValueError("LayerFS store creation failed")
        layer("project", "init", "shop/app", source)
    written = perf_counter() - start
    physical = allocation(store)
    start = perf_counter()
    if engine == "strata":
        strata("export", target)
    else:
        result = layer("project", "export", "shop/app", target)
        if result["file_count"] != len(expected):
            raise ValueError(result)
    exported = perf_counter() - start
    verify(target, expected)
    if engine == "strata":
        payload, index, redo, reusable = map(int, strata("usage", "-").split())
    else:
        info = layer("store", "get", "shop", "--with", "stats")
        stats = info["stats"]
        if info["engine"] != "sqlite" or stats["logical_bytes"] != total:
            raise ValueError(stats)
        payload, index, reusable = (stats[k] for k in (
            "stored_bytes", "metadata_bytes", "reusable_bytes"))
        redo = ""
        # A CLI helper can finish writing diagnostics after its parent has exited.
        # Keep the private home alive outside both measured intervals.
        sleep(0.5)
    return [physical, payload, index, redo, reusable, f"{written:.6f}", f"{exported:.6f}",
            f"{total / (1 << 20) / written:.3f}", f"{total / (1 << 20) / exported:.3f}", "pass"]


def library(root, rows, kind, scratch):
    """Use distinct regular files for a mixed library and its optional second copy."""
    if kind not in {"mixed", "double"}:
        expected = {r["name"]: r for r in rows if r["kind"] == kind}
        if not expected:
            raise ValueError(f"Empty class {kind}")
        return root / kind, expected
    expected = {}
    for copy in range(2 if kind == "double" else 1):
        for row in rows:
            group, name = row["kind"], row["name"]
            if group not in {"image", "audio", "video"} or name != Path(name).name:
                raise ValueError("Invalid media manifest")
            leaf = f"m{copy}-{group}-{name}"
            shutil.copyfile(root / group / name, scratch / leaf)
            expected[leaf] = row
    return scratch, expected


def main():
    """Alternate provider order, keeping timing and checks independent for every library."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("corpus", type=Path)
    parser.add_argument("strata", type=Path)
    parser.add_argument("layerfs", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--kinds", nargs="+", default=["image", "audio", "video"],
                        choices=("image", "audio", "video", "mixed", "double"))
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("rounds must be positive")
    args.strata = args.strata.resolve(strict=True)
    args.layerfs = args.layerfs.resolve(strict=True)
    root = args.corpus.resolve(strict=True)
    with (root / "manifest.csv").open() as manifest:
        rows = list(csv.DictReader(manifest))
    with args.report.open("x", newline="") as output:
        writer = csv.writer(output, lineterminator="\n")
        writer.writerow(["trial", "kind", "engine", "files", "logical", "source_disk", "disk",
                         "payload", "index", "redo", "reusable", "import_s", "export_s",
                         "import_mib_s", "export_mib_s", "verified"])
        for trial in range(1, args.rounds + 1):
            for index, kind in enumerate(args.kinds):
                with tempfile.TemporaryDirectory(dir=root.parent) as staged:
                    folder, expected = library(root, rows, kind, Path(staged))
                    total = sum(int(row["bytes"]) for row in expected.values())
                    physical = allocation(folder)
                    providers = ["strata", "layerfs"]
                    if (trial + index) % 2 == 0:
                        providers.reverse()
                    for provider in providers:
                        verify(folder, expected)
                        with tempfile.TemporaryDirectory(dir=root.parent) as tmp:
                            result = measure(provider, args, folder, expected, Path(tmp))
                        record = [trial, kind, provider, len(expected), total, physical, *result]
                        writer.writerow(record)
                        output.flush()
                        print(*record, flush=True)


if __name__ == "__main__":
    main()
