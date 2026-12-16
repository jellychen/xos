"""Compare two earlier, opposing merges and the tree selected by a later merge."""

import argparse
import csv
from hashlib import sha256
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile


def layer_case(cli, root, depth, early, reverse):
    """Use a fresh store, remember every immutable input and compare all exported bytes."""
    project = "shop/app"
    source = root / "source"
    source.mkdir()
    (source / "tag").write_bytes(b"v0")
    env = {**os.environ, "LAYERFS_ROOT": str(root / "store"), "LAYERFS_CALLER": "strata-test"}
    env.pop("LAYERFS_HOME", None)

    def call(*words, payload=None):
        proc = subprocess.run([cli, *words, "--json", "--detail"], input=payload, env=env,
                              cwd=root, capture_output=True, timeout=60)
        if proc.returncode:
            raise RuntimeError((words, proc.stdout, proc.stderr))
        return json.loads(proc.stdout)

    versions = []
    call("store", "create", "shop")
    base = call("project", "init", project, source)["commit"]
    versions.append(("main", base, {"tag": b"v0"}))
    for name in ("a", "b"):
        if call("branch", "fork", project, name)["commit"] != base:
            raise ValueError("Fork did not start at the initial tree")
    for branch in ("ab" if early else "ba"):
        if branch == "a":
            for i in range(1, depth + 1):
                value = str(i).encode()
                deep = call("file", "write", project, "a", "/unit", payload=value)["commit"]
                versions.append(("a", deep, {"tag": b"v0", "unit": value}))
        else:
            shallow = call("file", "write", project, "b", "/tag", payload=b"v1")["commit"]
            versions.append(("b", shallow, {"tag": b"v1"}))
    combined = {"tag": b"v1", "unit": str(depth).encode()}
    for left, right in (("a", "b"), ("b", "a")):
        reply = call("branch", "merge", project, left, right, "--into", left + right)
        if reply["merge_base"] != base or {reply["parent"], reply["second_parent"]} != {deep, shallow}:
            raise ValueError(reply)
        versions.append((left + right, reply["commit"], combined))
    tip = call("file", "write", project, "ab", "/tag", payload=b"v0")
    versions.append(("ab", tip["commit"], {**combined, "tag": b"v0"}))
    target, incoming = ("ba", "ab") if reverse else ("ab", "ba")
    result = call("branch", "merge", project, target, incoming)
    repeated = call("branch", "merge", project, target, incoming)
    if repeated["commit"] != result["commit"] or not repeated.get("unchanged"):
        raise ValueError(("Repeated merge changed the result", repeated))
    expected_base = deep if depth > 1 else min(deep, shallow)
    tag = b"v1" if expected_base == deep else b"v0"
    versions.append((target, result["commit"], {**combined, "tag": tag}))

    # Compare lists as well as content, including the old input versions after the second merge.
    size = 0
    for i, (branch, commit, expected) in enumerate(versions):
        destination = root / f"read-{i}"
        exported = call("project", "export", project, destination, "--branch", branch, "--at", commit)
        actual = {f.name: f.read_bytes() for f in destination.iterdir()}
        if exported["commit"] != commit or actual != expected:
            raise ValueError((commit, expected, actual))
        size += sum(map(len, actual.values()))
    if result["merge_base"] != expected_base:
        raise ValueError(("Unexpected LayerFS base", result))
    return {"depth": depth, "deep_first": int(early), "reverse": int(reverse),
            "deep": deep, "shallow": shallow, "base": result["merge_base"],
            "tag": actual["tag"].decode(), "versions": len(versions), "bytes": size,
            "sha256": sha256(actual["unit"] + b"\0" + actual["tag"]).hexdigest()}


def main():
    """Do not discard the allocation order, merge direction or per-layout failures."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("layerfs", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--depths", type=int, nargs="+", default=[2, 3, 5, 9, 17])
    args = parser.parse_args()
    if not all(1 <= n <= 4096 for n in args.depths) or len(set(args.depths)) != len(args.depths):
        parser.error("Use distinct depths between 1 and 4096")
    cli = args.layerfs.resolve(strict=True)
    binary = args.binary.resolve(strict=True)
    args.output.mkdir()
    failures = 0
    with (args.output / "layerfs.csv").open("x") as upstream, (args.output / "strata.csv").open("x") as local:
        for depth in args.depths:
            cases = {}
            for early in (0, 1):
                for reverse in (0, 1):
                    with tempfile.TemporaryDirectory(dir=args.output.resolve()) as scratch:
                        image = layer_case(cli, Path(scratch), depth, early, reverse)
                    if not upstream.tell():
                        writer = csv.DictWriter(upstream, fieldnames=list(image), lineterminator="\n")
                        writer.writeheader()
                    writer.writerow(image)
                    upstream.flush()
                    cases[early, reverse] = image
            for layout in ("single", "shared"):
                env = {**os.environ, "STRATA_TEST_BACKEND": "default"}
                for key in ("STRATA_TEST_WORKSPACES", "STRATA_TEST_LEGACY"):
                    env.pop(key, None)
                if layout == "shared":
                    env["STRATA_TEST_WORKSPACES"] = "1"
                output = subprocess.run([binary, str(depth)], env=env, text=True, check=True,
                                        capture_output=True, timeout=1800)
                seen = set()
                for row in csv.DictReader(io.StringIO(output.stdout)):
                    key = int(row["deep_first"]), int(row["reverse"])
                    identity = (*key, int(row["pruned"]))
                    if int(row["depth"]) != depth or identity in seen or identity[-1] not in (0, 1, 2):
                        raise ValueError(row)
                    seen.add(identity)
                    oracle = cases[key]
                    row["layout"] = layout
                    row["layerfs_tag"] = oracle["tag"]
                    expected = int(row["deep"])
                    if depth == 1:
                        expected = min(expected, int(row["shallow"]))
                    if int(row["base"]) != expected or row["result"] != "pass":
                        raise ValueError(("Unexpected Strata base or result", row))
                    row["comparison"] = "pass" if row["tag"] == oracle["tag"] else "different"
                    if row["comparison"] != "pass":
                        failures += 1
                    if not local.tell():
                        records = csv.DictWriter(local, fieldnames=list(row), lineterminator="\n")
                        records.writeheader()
                    records.writerow(row)
                local.flush()
                if len(seen) != 12:
                    raise ValueError("Incomplete Strata run")
            print(f"depth {depth} checked both layouts and both directions", flush=True)
    if failures:
        raise SystemExit(f"{failures} different results")


if __name__ == "__main__":
    main()
