"""Drain the audit journal into lossless four-backend frames with bounded scratch space.

Start three-examples-audit.mjs with --scene-output pointing to a fresh temporary directory
and --scene-budget-mib 512. Pass that directory as --consume-temporary-inputs. The consumer
removes only completed scene packets after all four backend results have been persisted.
Use three-scene-compare.py --compact to compare the lossless outputs.
"""

import argparse
import concurrent.futures
import hashlib
import json
import re
import runpy
import time
from pathlib import Path

from PIL import Image

BATCH = runpy.run_path(str(Path(__file__).with_name("three-scene-batch.py")))
BACKENDS = BATCH["BACKENDS"]


def Read(path):
    """Load a completed inventory or start a new one."""
    return json.loads(path.read_text(encoding="utf8")) if path.is_file() else {}


def Write(path, document):
    """Publish only complete snapshots so a stopped job can resume."""
    temporary = path.with_suffix(".tmp")
    temporary.write_text(json.dumps(document, indent=2) + "\n", encoding="utf8")
    temporary.replace(path)


def Replay(backend, names, options):
    """Use the regular device batch runner. PNG preserves all decoded RGB bytes."""
    BATCH["RunBackend"](backend, names, options)
    directory = options.work / backend
    states = Read(directory / "results.json")
    for name in names:
        if states[name] != "rendered":
            continue
        raw = directory / (name + ".ppm")
        destination = directory / (name + ".png")
        with Image.open(raw) as image:
            if image.mode != "RGB":
                raise ValueError("Missing RGB data for " + name)
            image.save(destination, compress_level=2)
        raw.unlink()
    return states


def Pending(options, completed):
    """Consume only journaled, complete scene packets. Page order can vary across workers."""
    journal = options.audit / "examples.jsonl"
    finished = options.audit / "examples.json"
    if finished.is_file():
        rows = Read(finished)["results"]
    else:
        lines = journal.read_bytes().split(b"\n")[:-1] if journal.exists() else []
        rows = [json.loads(line) for line in lines if line]
    pending = {}
    for row in rows:
        name = row["id"]
        size = (row.get("sceneCapture") or {}).get("length", 0)
        if row.get("exclusion") or name in completed or not size:
            continue
        if not re.fullmatch("[a-zA-Z0-9_-]+", name):
            raise ValueError("Invalid scene identifier")
        pending[name] = size
    return pending, finished.is_file()


def Main():
    """Wait for the producer and drain each batch after all four devices finish."""
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ["audit", "work", "runner", "windows"]:
        parser.add_argument("--" + option, required=True, type=Path)
    parser.add_argument("--consume-temporary-inputs", required=True, type=Path, dest="scenes")
    parser.add_argument("--angle", type=Path)
    parser.add_argument("--batch", type=int, default=64)
    parser.add_argument("--timeout", type=int, default=180)
    parser.add_argument("--jobs", type=int, choices=range(1, 5), default=3)
    options = parser.parse_args()
    if options.batch < 1 or options.timeout < 1:
        parser.error("Batch size and timeout must be positive")
    options.work.mkdir(exist_ok=True, parents=True)
    ledger = options.work / "completed.json"
    completed = Read(ledger)
    options.digests = dict(completed)
    options.select = True
    last = time.monotonic()
    with concurrent.futures.ThreadPoolExecutor(max_workers=options.jobs) as executor:
        while True:
            pending, finished = Pending(options, completed)
            if finished and not pending:
                break
            elapsed = time.monotonic() - last
            if not pending or (not finished and len(pending) < options.batch and
                               sum(pending.values()) < 256 * 1048576 and elapsed < 20):
                if elapsed > options.timeout:
                    raise TimeoutError("No completed scene packets from browser")
                time.sleep(1)
                continue
            names = list(pending)[:options.batch]
            for name in names:
                packet = options.scenes / (name + ".nxr")
                if packet.is_symlink() or packet.stat().st_size != pending[name]:
                    raise ValueError("Unexpected scene data for " + name)
                options.digests[name] = hashlib.sha256(packet.read_bytes()).hexdigest()
            jobs = {api: executor.submit(Replay, api, names, options) for api in reversed(BACKENDS)}
            states = {api: job.result() for api, job in jobs.items()}
            # A partial timeout must not destroy the only copy of a frozen
            # pose. Commit the successful subset and resume the rest in place.
            failures = []
            accepted = {}
            for name in names:
                missing = [api for api, results in states.items() if results.get(name) != "rendered"
                           or not (options.work / api / (name + ".png")).is_file()]
                if missing:
                    failures.append(name + " (" + ", ".join(missing) + ")")
                    continue
                packet = options.scenes / (name + ".nxr")
                if hashlib.sha256(packet.read_bytes()).hexdigest() != options.digests[name]:
                    raise ValueError("Scene changed during replay for " + name)
                accepted[name] = options.digests[name]
            completed.update(accepted)
            Write(ledger, completed)
            for name in accepted:
                (options.scenes / (name + ".nxr")).unlink()
            print("Completed", len(completed), "scene packets", flush=True)
            if failures:
                raise RuntimeError("Retained incomplete scene packets for retry: " + ", ".join(failures))
            last = time.monotonic()


if __name__ == "__main__":
    Main()
