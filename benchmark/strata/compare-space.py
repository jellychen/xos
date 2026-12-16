"""Measure the final disk usage of closed Strata volumes and local LayerFS SQLite stores."""

import argparse
import csv
import filecmp
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def allocation(path: Path) -> int:
    """Count allocated KiB, including auxiliary files when measuring the whole LayerFS root."""
    return int(subprocess.check_output(["du", "-sk", str(path)], text=True).split()[0]) * 1024


def measure(cli: Path, sample: Path, row: dict[str, str],
            source_file: Path | None = None) -> dict[str, str | int]:
    """Import exactly the same bytes, measure the closed store and check the exported result."""
    pattern = row["pattern"]
    volume = sample / f"{pattern}.strata"
    with tempfile.TemporaryDirectory(dir=sample) as directory:
        work = Path(directory)
        root, source, exported = work / "layer", work / "source", work / "export"
        source.mkdir()
        original = source / "data"
        if source_file is None:
            (sample / f"{pattern}.original").rename(original)
        else:
            shutil.copyfile(source_file, original)
        env = {**os.environ, "LAYERFS_ROOT": str(root), "LAYERFS_CALLER": "strata-test"}
        env.pop("LAYERFS_HOME", None)

        def call(*arguments: str) -> dict:
            """Run each operation in an independent CLI process with a private home."""
            output = subprocess.check_output(
                [str(cli), *arguments, "--json"], cwd=work, env=env, text=True,
            )
            return json.loads(output)

        if not call("store", "create", "shop")["ok"]:
            raise RuntimeError("LayerFS store creation did not succeed")
        call("project", "init", "shop/app", str(source))
        after_import = allocation(root)
        store = call("store", "get", "shop", "--with", "stats")
        stats = store["stats"]
        if store["engine"] != "sqlite" or stats["logical_bytes"] != original.stat().st_size:
            raise RuntimeError(f"unexpected import result {store}")
        if row["verified"] != "pass" or original.stat().st_size != int(row["input_bytes"]):
            raise RuntimeError("Strata verification or input size failed")
        result = {
            "pattern": source_file.name if source_file else pattern,
            "input": original.stat().st_size, "input_disk": allocation(source_file or original),
            "strata_payload": row["payload_bytes"],
            "strata_index": row["index_bytes"], "strata_redo": row["redo_bytes"],
            "strata_size": volume.stat().st_size, "strata_disk": allocation(volume),
            "layerfs_stored": stats["stored_bytes"], "layerfs_metadata": stats["metadata_bytes"],
            "layerfs_reusable": stats["reusable_bytes"], "layerfs_size": stats["size"],
            "layerfs_import_disk": after_import, "layerfs_disk": allocation(root),
        }
        exported_stats = call("project", "export", "shop/app", str(exported))
        if exported_stats["file_count"] != 1 or not filecmp.cmp(
            original, exported / "data", shallow=False,
        ):
            raise RuntimeError(f"LayerFS export differs for {pattern}")
        return {**result, "verified": "pass"}


def main() -> None:
    """Generate verified samples and record only successful matching pairs."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("strata", type=Path, help="strata_compression executable")
    parser.add_argument("layerfs", type=Path, help="LayerFS 2.0 CLI executable")
    parser.add_argument("report", type=Path, help="new CSV output file")
    parser.add_argument("--file", type=Path, action="append",
                        help="measure this local input with compression off and on, repeatable")
    args = parser.parse_args()
    cli = args.layerfs.resolve(strict=True)
    strata = args.strata.resolve(strict=True)
    env = {**os.environ, "STRATA_TEST_BACKEND": "default"}
    if args.file:
        with args.report.open("x", newline="", encoding="utf-8") as stream:
            for index, source in enumerate(args.file):
                with tempfile.TemporaryDirectory(prefix="strata-real-") as workdir:
                    sample = Path(workdir) / "input"
                    output = subprocess.check_output(
                        [str(strata), "--file", str(source), str(sample)], text=True, env=env,
                    )
                    rows = list(csv.DictReader(output.splitlines()))
                    if [r["pattern"] for r in rows] != ["off", "on"] or any(
                        row["verified"] != "pass" for row in rows
                    ):
                        raise RuntimeError("build with compression and verify both volumes")
                    result = measure(cli, sample, rows[1], source)
                    result["off_size"] = (sample / "off.strata").stat().st_size
                    result["off_disk"] = allocation(sample / "off.strata")
                    if index == 0:
                        writer = csv.DictWriter(stream, fieldnames=list(result), lineterminator="\n")
                        writer.writeheader()
                    writer.writerow(result)
                    stream.flush()
        return
    with tempfile.TemporaryDirectory(prefix="strata-space-") as workdir:
        sample = Path(workdir) / "input"
        output = subprocess.check_output(
            [str(strata), "--host", str(sample)], text=True, env=env,
        )
        rows = list(csv.DictReader(output.splitlines()))
        if [r["pattern"] for r in rows] != ["log", "mixed", "random", "repeated"]:
            raise RuntimeError("build Strata with compression and deduplication enabled")
        with args.report.open("x", newline="", encoding="utf-8") as stream:
            for index, row in enumerate(rows):
                print(f"Comparing {row['pattern']}", flush=True)
                result = measure(cli, sample, row)
                if index == 0:
                    writer = csv.DictWriter(stream, fieldnames=list(result), lineterminator="\n")
                    writer.writeheader()
                writer.writerow(result)
                stream.flush()


if __name__ == "__main__":
    main()
