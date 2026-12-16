"""Compare the public merge calls over real inputs, excluding setup and validation."""

import argparse
import csv
from hashlib import sha256
import os
from pathlib import Path
import re
import runpy
import statistics
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
UPSTREAM = runpy.run_path(str(HERE / "compare-tree-batch.py"))["upstream"]
ALLOCATION = runpy.run_path(str(HERE / "compare-space.py"))["allocation"]
GENERATOR = runpy.run_path(str(HERE / "compare-tree.py"))
CASES = ("move-left", "move-right", "text", "conflict", "recreate-target", "recreate-source")


def fixture(files, name):
    """Include each requested file unmodified, and a real document with two independent edits."""
    base = {"/src": None}
    base.update((f"/src/input-{i}", path.read_bytes()) for i, path in enumerate(files))
    notes = (HERE.parents[1] / "components/strata/README.md").read_bytes()
    base["/src/notes"] = notes
    base["/src/obsolete"] = b"removed"
    if name.startswith("recreate-"):
        fresh = [("rm", "/src", "--recursive"), ("mkdir", "/src"),
                 ("write", "/src/notes", b"Start\n" + notes)]
        peer = [("write", "/src/notes", notes + b"\nEnd")]
        if name == "recreate-source":
            fresh, peer = peer, fresh
        return base, {"left": fresh, "right": peer}
    moving = [("mv", "/src", "/next")]
    editing = [("rm", "/src/obsolete"), ("write", "/src/new", b"new")]
    if name in ("text", "conflict"):
        moving.append(("write", "/next/notes", b"Start\n" + notes))
        other = notes + b"\nEnd" if name == "text" else b"Other\n" + notes
        editing.append(("write", "/src/notes", other))
    actions = {"left": moving, "right": editing}
    if name == "move-right":
        actions = {"left": editing, "right": moving}
    return base, actions


def measure(root, strata, cli, sdk, files, case):
    """Use one commit per branch and compare all retained names and bytes after reopening."""
    base, actions = fixture(files, case)
    layer_ns, error, images = UPSTREAM(root, cli, sdk, base, actions)
    if (case == "conflict") != bool(error) or error.get("conflicts", []) != (
            ["/next/notes"] if error else []):
        raise ValueError((case, error))
    fixtures = root / "fixtures"
    fixtures.mkdir()

    def record(data):
        """Use fixture names accepted by the isolated C++ replay driver."""
        key = sha256(data).hexdigest()
        if not (fixtures / key).exists():
            (fixtures / key).write_bytes(data)
        return key

    def translate(operation):
        """Replay the exact submitted change in the local developer interface."""
        op, path, *args = operation
        if op == "mv":
            return f"rename {path} {args[0]}"
        if op == "mkdir":
            return f"mkdir {path}"
        if op == "rm":
            if args:
                if path != "/src" or args != ["--recursive"]:
                    raise ValueError(operation)
                return "\n".join([f"delete {p}" for p in base if p != path] + [f"rmdir {path}"])
            return f"delete {path}"
        return f"write {path} {record(args[0])}"

    commands = ["mkdir /src"]
    commands += [f"write {p} {record(v)}" for p, v in base.items() if v is not None]
    commands += ["version base", "fork left", "fork right"]
    for branch, edits in actions.items():
        commands.append(f"checkout {branch}")
        commands.extend(map(translate, edits))
        commands.append(f"version {branch}")
    commands.extend(["reopen", "time-conflict left right /next/notes" if error else
                     "time-merge left right merged", "reopen"])
    size = 0
    for label, tree in images.items():
        snapshot = "left" if label == "merged" and error else label
        manifest = "".join(f"{p} {record(v) if v is not None else '-'}\n"
                           for p, v in sorted(tree.items()))
        commands.append(f"verify {snapshot} {record(manifest.encode())}")
        size += sum(len(v or b"") for v in tree.values())
    (fixtures / "commands").write_text("\n".join(commands) + "\n")
    store = root / "strata"
    env = {**os.environ, "STRATA_TEST_BACKEND": "default"}
    for key in ("STRATA_TEST_COMPRESSION", "STRATA_TEST_LEGACY"):
        env.pop(key, None)
    proc = subprocess.run([strata, fixtures, store], cwd=root, env=env, text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    if proc.returncode:
        raise RuntimeError((case, proc.stderr))
    row, = csv.DictReader(proc.stdout.splitlines())
    if int(row["verified_bytes"]) != size or int(row["versions"]) != (3 if error else 4):
        raise ValueError(row)
    match = re.search(r"merge_ns=(\d+) flush_ns=(\d+)", proc.stderr)
    local, flush = map(int, match.groups())
    if min(layer_ns, local, flush) <= 0:
        raise ValueError("nonpositive duration")
    return layer_ns, local, flush, size, ALLOCATION(root / "home"), ALLOCATION(store)


def run(strata, cli, sdk, files, report, trials=3):
    """Keep every measured duration and gate each workload on its own median."""
    failed = []
    with report.open("x", newline="") as output:
        rows = csv.writer(output, lineterminator="\n")
        rows.writerow(("case", "trial", "layerfs_ns", "strata_ns", "flush_ns", "checked_bytes",
                       "layerfs_disk", "strata_disk", "verified"))
        for case in CASES:
            data = []
            for trial in range(1, trials + 1):
                with tempfile.TemporaryDirectory() as folder:
                    metrics = measure(Path(folder), strata, cli, sdk, files, case)
                rows.writerow((case, trial, *metrics, "pass"))
                output.flush()
                data.append(metrics)
            layer, local, flush = [statistics.median(row[i] for row in data) for i in range(3)]
            combined = statistics.median(row[1] + row[2] for row in data)
            print(f"{case} LayerFS {layer} ns Strata {local} ns flush {flush} ns "
                  f"through flush {combined} ns foreground ratio {layer / local:.3f}", flush=True)
            if local * 3 > layer:
                failed.append(f"speed/{case}")
            if any(not 0 < row[-1] < row[-2] for row in data):
                failed.append(f"disk/{case}")
    return failed


def main():
    """Run independently against the same SDK executable as the release matrix."""
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("strata", "layerfs", "sdk", "output"):
        parser.add_argument(field, type=Path)
    parser.add_argument("--file", type=Path, action="append", required=True)
    parser.add_argument("--trials", type=int, default=3)
    args = parser.parse_args()
    if args.trials < 1:
        parser.error("Need at least one trial")
    failures = run(args.strata.resolve(), args.layerfs.resolve(), args.sdk.resolve(),
                   args.file, args.output, args.trials)
    if failures:
        raise SystemExit(f"Targets missed on {failures}")


if __name__ == "__main__":
    main()
