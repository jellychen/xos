"""Run one commit per side against both engines and compare their complete exported images."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import json
import os
from pathlib import Path
import runpy
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
GENERATOR = runpy.run_path(str(HERE / "tree-stress.py"))
INPUTS = ("base", "left", "right")


def batch(changes):
    """Encode the same ordered edits as a single LayerFS file.apply operation."""
    payload = []
    for op, path, *args in changes:
        if op == "mv":
            payload.append({"op": op, "from": path, "to": args[0]})
        elif op == "write":
            payload.append({"op": op, "path": path, "content": args[0].decode()})
        elif op == "rm" and args:
            payload.append({"op": op, "path": path, "recursive": True})
        else:
            payload.append({"op": op, "path": path})
    return json.dumps(payload).encode()


def upstream(root, cli, sdk, base, operations, checkpoints=(), *, record_errors=False):
    """Export the branch images and any deletion checkpoints after closing the store."""
    home = root / "home"
    source = root / "source"
    source.mkdir()
    env = {**os.environ, "LAYERFS_ROOT": str(home), "LAYERFS_CALLER": "strata-test"}
    env.pop("LAYERFS_HOME", None)
    for path, value in base.items():
        file = source / path[1:]
        if value is None:
            file.mkdir()
        else:
            file.write_bytes(value)

    def call(*arguments, data=None):
        """Require a successful LayerFS operation outside the measured merge."""
        proc = subprocess.run([cli, *arguments, "--json"], cwd=root, env=env, input=data,
                              capture_output=True, check=False)
        if proc.returncode:
            raise RuntimeError((arguments, proc.stderr, proc.stdout))
        return json.loads(proc.stdout)

    call("store", "create", "shop")
    call("project", "init", "shop/app", source)
    commits = {}
    exports = {"base": "main", "left": "left", "right": "right", "merged": "left"}
    for branch, edits in operations.items():
        call("branch", "fork", "shop/app", branch)
        if branch in checkpoints:
            key = "removed-" + branch
            exports[key] = branch
            commits[key] = call("file", "apply", "shop/app", branch, data=batch(edits[:1]))["commit"]
            edits = edits[1:]
        commits[branch] = call("file", "apply", "shop/app", branch, data=batch(edits))["commit"]
    output = subprocess.check_output([sdk, root, "tree"], env=env, cwd=root, text=True)
    duration, reply = output.splitlines()
    result = json.loads(reply)
    failure = result.get("refused", {})
    if "value" not in result and not (failure.get("error") == "Conflict" or
                                      (record_errors and failure.get("error") == "Failed")):
        raise RuntimeError(result)
    after = call("branch", "get", "shop/app", "left")["commit"]
    if after != (commits["left"] if failure else result["value"]["commit"]):
        raise RuntimeError("LayerFS destination changed unexpectedly")
    if call("branch", "get", "shop/app", "right")["commit"] != commits["right"]:
        raise RuntimeError("LayerFS source changed unexpectedly")
    views = {}
    for label, branch in exports.items():
        dest = root / label
        at = ["--at", commits[label]] if label in commits else []
        call("project", "export", "shop/app", dest, "--branch", branch, *at)
        views[label] = {"/" + p.relative_to(dest).as_posix(): p.read_bytes() if p.is_file() else None
                        for p in dest.rglob("*")}
    return int(duration), failure, views


def compare(args, corpus, trial):
    """Use a fresh isolated LayerFS database and a new Strata volume for each comparison."""
    mode = ("clean", "one", "clean", "many")[trial % 4]
    seed = args.seed + trial
    program, model, _, groups, edits = GENERATOR["scenario"](corpus, args.width, seed, mode)
    with tempfile.TemporaryDirectory() as folder:
        _, failure, images = upstream(Path(folder), args.layerfs, args.sdk, model["base"], edits)
    shared = (trial // 4) % 2 == 1
    checks = validate(args.strata, program, model, failure, images, trial, shared)
    return (trial, seed, "workspace" if shared else "standalone", mode, len(groups),
            sum(map(len, edits.values())), *checks)


def validate(binary, program, model, failure, images, trial, shared):
    """Check both input histories, the selected names and every observed byte."""
    env = {**os.environ, "STRATA_TEST_BACKEND": "default"}
    env.pop("STRATA_TEST_LEGACY", None)
    env.pop("STRATA_TEST_WORKSPACES", None)
    if shared:
        env["STRATA_TEST_WORKSPACES"] = "1"
    proc = subprocess.run([binary], env=env, text=True, input="\n".join(program) + "\n",
                          capture_output=True, check=True, timeout=180)
    header, *rows = proc.stdout.splitlines()
    decision, count, *paths = header.split("\t")
    reference = sorted(failure.get("conflicts", []))
    total = failure.get("conflict_count", len(reference))
    errors = []
    if failure.get("error") == "Failed":
        # There is no upstream merge decision or path set. The specialised
        # caller reports the refusal separately, even when the trees agree.
        if decision != "conflict" or int(count) <= 0:
            errors.append("unprotected")
    elif decision != ("conflict" if failure else "clean") or int(count) != total:
        errors.append(f"decision-{decision}-{total}-{count}")
    if failure.get("error") != "Failed" and sorted(paths) != reference:
        errors.append("paths")
    for name in images.keys() - {"merged"}:
        if images[name] != model[name]:
            raise RuntimeError((trial, name, "input bytes differed before merge"))
    views = {**images, "active": images["right"], "rollback": images["base"],
             "checkout": images["merged"], "restored": images["merged"]}
    actual = {}
    for line in rows:
        label, name, data = line.split("\t")
        view = actual.setdefault(label, {})
        if name in view:
            raise ValueError((trial, label, name))
        view[name] = None if data == "dir" else bytes.fromhex(data)
    for label, expected in views.items():
        if actual[label] != expected:
            errors.append(label)
    errors.extend(sorted(actual.keys() - views.keys()))
    digest = GENERATOR["DIGEST"]
    size = sum(len(v or b"") for tree in views.values() for v in tree.values())
    inputs = [digest(image[label]) for label in INPUTS for image in (images, actual)]
    return (size, total, int(count), "|".join(reference),
            "|".join(sorted(paths)), digest(images["merged"]), digest(actual["merged"]),
            *inputs, "|".join(errors) or "pass")


def main():
    """Report a mismatch even if only one of the historical or selected views differs."""
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("strata", "layerfs"):
        parser.add_argument(field, type=Path)
    parser.add_argument("sdk", type=Path,
                        help="LayerFS checkout to build, or an existing layerfs-branch executable")
    for field in ("oracle", "output"):
        parser.add_argument(field, type=Path)
    parser.add_argument("--seed", type=int, default=612160)
    parser.add_argument("--start", type=int, default=0)
    parser.add_argument("--rounds", type=int, default=64)
    parser.add_argument("--width", type=int, default=16)
    parser.add_argument("--jobs", type=int, default=3)
    args = parser.parse_args()
    if args.rounds < 1 or args.jobs < 1 or args.start < 0 or not 1 <= args.width <= 20:
        parser.error("Use positive rounds and jobs and 1 to 20 groups for complete conflict lists")
    for name in ("strata", "layerfs", "sdk"):
        setattr(args, name, getattr(args, name).resolve(strict=True))
    cases = GENERATOR["source_cases"](args.oracle)
    with_probe(args.sdk, lambda sdk: execute(args, cases, sdk))


def with_probe(path, action):
    """Share the same public SDK build between the two differential drivers."""
    if path.is_file():
        return action(path)
    client = runpy.run_path(str(HERE / "compare-layerfs.py"))
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder).resolve()
        env = {**os.environ, "CARGO_TARGET_DIR": str(root / "build")}
        libraries = client["build"](path, env)
        return action(client["compile_probe"]("layerfs-branch", path, root, libraries, env))


def execute(args, cases, sdk):
    """Record each completed seed with paired fingerprints for all four snapshots."""
    args.sdk = sdk
    failed = []
    with args.output.open("x", newline="") as stream, ThreadPoolExecutor(args.jobs) as pool:
        rows = csv.writer(stream, lineterminator="\n")
        inputs = [f"{prefix}{label}_sha256" for label in INPUTS for prefix in ("lf_", "")]
        rows.writerow(("trial", "seed", "layout", "mode", "groups", "edits", "bytes",
                       "lf_count", "count", "lf_conflicts", "conflicts", "lf_sha256", "sha256",
                       *inputs, "result"))
        trials = range(args.start, args.start + args.rounds)
        for row in pool.map(lambda i: compare(args, cases, i), trials):
            rows.writerow(row)
            stream.flush()
            if row[-1] != "pass":
                failed.append(row[0])
    if failed:
        raise SystemExit(f"Differences at trials {failed}")


if __name__ == "__main__":
    main()
