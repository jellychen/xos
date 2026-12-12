"""Run native scene replays in bounded batches, keeping failures separate from missing inputs."""

import argparse
import concurrent.futures
import hashlib
import json
import re
import subprocess
from pathlib import Path


BACKENDS = ("metal", "gles", "vulkan", "d3d12")


def RunBackend(backend, ids, options):
    """Reuse a device while isolating failed scenes from later work on the same backend."""
    destination = options.work / backend
    destination.mkdir(parents=True, exist_ok=True)
    command = options.windows if backend == "d3d12" else options.runner
    arguments = [str(command), "--backend=" + backend, "--input=" + str(options.scenes.resolve()),
                 "--output=" + str(destination.resolve())]
    if backend == "gles" and options.angle:
        arguments.append("--angle-dir=" + str(options.angle.resolve()))
    listing = destination / "batch.txt"
    log = destination / "render.log"
    results = {}
    with log.open("w", encoding="utf8") as output:
        for offset in range(0, len(ids), options.batch):
            pending = ids[offset:offset + options.batch]
            for key in pending:
                (destination / (key + ".ppm")).unlink(missing_ok=True)
            while pending:
                listing.write_text("".join(key + "\n" for key in pending), encoding="ascii")
                cursor = output.tell()
                try:
                    job = subprocess.run([*arguments, "--list=" + str(listing.resolve())],
                                         timeout=options.timeout, stdout=output, stderr=output)
                    error = f"runner exit {job.returncode}"
                except subprocess.TimeoutExpired:
                    error = "batch timeout"
                output.flush()
                with log.open("rb") as evidence:
                    evidence.seek(cursor)
                    lines = evidence.read().decode("utf8", errors="replace").splitlines()
                active = None
                for line in lines:
                    status, _, tail = line.partition(" ")
                    name, _, reason = tail.partition(" ")
                    if name not in pending:
                        continue
                    if status == "START":
                        active = name
                    elif status == "OK" and (destination / (name + ".ppm")).is_file():
                        results[name] = "rendered"
                    elif status == "FAIL":
                        results[name] = reason or "render failed"
                if active is None:
                    for name in pending:
                        results[name] = error + " before scene initialization"
                elif active not in results:
                    results[active] = error
                pending = [name for name in pending if name not in results]
            print(backend, len(results), "of", len(ids), "rendered",
                  sum(status == "rendered" for status in results.values()), flush=True)
    # A selected retry must not drop other frames or give old results credit for changed inputs.
    path = destination / "results.json"
    inventory = destination / "inputs.json"
    report = {}
    if options.select and path.exists() and inventory.exists():
        previous = json.loads(inventory.read_text())
        report = {key: value for key, value in json.loads(path.read_text()).items()
                  if key in options.digests and previous.get(key) == options.digests[key]}
    report.update(results)
    path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")
    inventory.write_text(json.dumps(options.digests, indent=2) + "\n", encoding="utf8")
    return all(status == "rendered" for status in results.values())


def Main():
    """Consume only input identifiers from the audit. No reference file is passed to Nerion."""
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ["scenes", "report", "work"]:
        parser.add_argument("--" + option, required=True, type=Path)
    parser.add_argument("--runner", type=Path)
    parser.add_argument("--windows", type=Path)
    parser.add_argument("--backends", nargs="+", choices=BACKENDS, default=("d3d12", "metal", "vulkan", "gles"),
                        help="rerun the specified devices using unchanged scene inputs")
    parser.add_argument("--angle", type=Path)
    parser.add_argument("--batch", type=int, default=64)
    parser.add_argument("--jobs", type=int, choices=range(1, 5), default=2)
    parser.add_argument("--timeout", type=int, default=240)
    parser.add_argument("--select", type=Path, help="one example id per line")
    options = parser.parse_args()
    if len(set(options.backends)) != len(options.backends):
        parser.error("Duplicate backends would overwrite each other's captures")
    if "d3d12" in options.backends and not options.windows:
        parser.error("D3D12 requires --windows")
    if any(key != "d3d12" for key in options.backends) and not options.runner:
        parser.error("Metal, Vulkan and GLES require --runner")
    if options.batch < 1 or options.timeout < 1:
        parser.error("Batch size and timeout must be positive")
    rows = json.loads(options.report.read_text(encoding="utf8"))["results"]
    ids = [row["id"] for row in rows if not row.get("exclusion") and
           (row.get("sceneCapture") or {}).get("length", 0)]
    if not ids or len(ids) != len(set(ids)) or any(not re.fullmatch("[a-zA-Z0-9_-]+", key) for key in ids):
        parser.error("Expected unique, valid scene ids")
    options.digests = {}
    for key in ids:
        digest = hashlib.sha256()
        with (options.scenes / (key + ".nxr")).open("rb") as stream:
            for block in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(block)
        options.digests[key] = digest.hexdigest()
    if options.select:
        chosen = set(options.select.read_text(encoding="ascii").splitlines())
        ids = [key for key in ids if key in chosen]
        if not chosen or chosen != set(ids):
            parser.error("Selection includes missing inputs")
    with concurrent.futures.ThreadPoolExecutor(max_workers=options.jobs) as executor:
        checks = list(executor.map(lambda backend: RunBackend(backend, ids, options), options.backends))
    if not all(checks):
        raise SystemExit(1)


if __name__ == "__main__":
    Main()
