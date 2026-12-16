"""Compare forced publications and both merge directions in independent stores."""

import argparse
import csv
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile


def workspace(cli, root):
    """Open two branches in a new isolated LayerFS project."""
    project = "shop/app"
    source = root / "input"
    source.mkdir()
    (source / "tag").write_bytes(b"v0")
    env = {**os.environ, "LAYERFS_ROOT": str(root / "home"), "LAYERFS_CALLER": "strata-test"}
    env.pop("LAYERFS_HOME", None)

    def request(op, *args, data=None, error=None):
        words = op.split() + ([] if op.startswith("store ") else [project]) + list(args)
        result = subprocess.run([cli, *words, "--detail", "--json"], env=env, cwd=root,
                                input=data, capture_output=True, timeout=60)
        reply = json.loads(result.stderr if result.returncode else result.stdout)
        if bool(result.returncode) != bool(error) or reply.get("error") != error:
            raise ValueError((words, result.returncode, reply))
        return reply

    request("store create", "shop")
    base = request("project init", source)["commit"]
    for name in ("a", "b"):
        request("branch fork", name)
    return request, base


def lifecycle(cli, root):
    """Check equality after authorization, a revert, partial publication and retries."""
    request, base = workspace(cli, root)
    a = request("file write", "a", "/tag", data=b"v1")["commit"]
    request("file write", "b", "/tag", data=b"v1")
    first = request("branch publish", "a")["commit"]
    request("branch publish", "b", error="Conflict")
    equal = request("branch publish", "b", "--force")
    request("branch fork", "child")
    request("file write", "child", "/tag", data=b"v2")
    request("file write", "child", "/tag", data=b"v1")
    reverted = request("branch publish", "child")
    for reply in (equal, reverted):
        if not reply["unchanged"] or reply["commit"] != first:
            raise ValueError(reply)
    if request("branch get", "main")["commit"] != first:
        raise ValueError("Equal content changed main")

    x = request("file write", "a", "/x", data=b"x")["commit"]
    y = request("file write", "a", "/y", data=b"y")["commit"]
    second = request("branch publish", "a", "--at", x)
    third = request("branch publish", "a", "--expected", second["commit"])
    if second["source_commit"] != x or third["source_commit"] != y:
        raise ValueError((second, third))
    for source, layer in ((a, first), (x, second["commit"]), (y, third["commit"])):
        retry = request("branch publish", "a", "--at", source, "--expected", base, "--force")
        if not retry["unchanged"] or retry["commit"] != layer:
            raise ValueError(retry)
    if request("branch get", "main")["commit"] != third["commit"]:
        raise ValueError("Retry changed main")
    path = root / "final"
    request("project export", path, "--branch", "main")
    if {f.name: f.read_bytes() for f in path.iterdir()} != {"tag": b"v1", "x": b"x", "y": b"y"}:
        raise ValueError("Incorrect main tree")
    return dict(first=first, equal=equal["commit"], reverted=reverted["commit"],
                second=second["commit"], third=third["commit"], retries=3, views=1)


def reference(cli, root, reverse, strict):
    """Run LayerFS on an isolated store, validating the exported file bytes."""
    request, base = workspace(cli, root)
    a = request("file write", "a", "/tag", data=b"v1")["commit"]
    b = request("file write", "b", "/other", data=b"B")["commit"]
    first = request("branch publish", "a")["commit"]
    request("branch fork", "pre")
    old = request("file write", "pre", "/old", data=b"old")["commit"]
    request("branch publish", "b", error="Conflict")
    if strict:
        request("branch publish", "b", "--expected", first, error="Conflict")
        request("branch publish", "b", "--expected", base, "--force", error="Conflict")
    second = request("branch publish", "b", "--expected", first, "--force")["commit"]
    request("branch fork", "post")
    new = request("file write", "post", "/new", data=b"new")["commit"]
    if strict:
        for extra in ([], ["--force"]):
            retry = request("branch publish", "a", "--expected", base, *extra)
            if not retry["unchanged"] or retry["commit"] != first:
                raise ValueError(retry)
            if request("branch get", "main")["commit"] != second:
                raise ValueError("A publication retry replaced main")
        request("branch fork", "empty")
        request("branch publish", "empty", error="NotFound")
        request("branch remove", "empty")

    # Check the original commits before retiring the two names.
    images = [("main", base, {"tag": b"v0"}), ("a", a, {"tag": b"v1"}),
              ("b", b, {"tag": b"v0", "other": b"B"})]

    def verify(branch, commit, expected):
        path = root / f"{branch}-{commit}"
        result = request("project export", path, "--branch", branch, "--at", commit)
        actual = {f.name: f.read_bytes() for f in path.iterdir()}
        if result["commit"] != commit or actual != expected:
            raise ValueError((branch, commit, actual, expected))
        return actual

    for view in images:
        verify(*view)
    for name in ("a", "b"):
        request("branch remove", name)
    target, incoming = ("pre", "post") if reverse else ("post", "pre")
    result = request("branch merge", target, incoming)
    repeated = request("branch merge", target, incoming)
    if result["merge_base"] != first or repeated["commit"] != result["commit"] or not repeated["unchanged"]:
        raise ValueError((result, repeated))
    verify("main", first, {"tag": b"v1"})
    verify("main", second, {"tag": b"v0", "other": b"B"})
    verify("pre", old, {"tag": b"v1", "old": b"old"})
    verify("post", new, {"tag": b"v0", "other": b"B", "new": b"new"})
    tree = verify(target, result["commit"],
                  {"tag": b"v0", "other": b"B", "old": b"old", "new": b"new"})
    return dict(reverse=reverse, strict=strict, first=first, second=second,
                base=result["merge_base"], tag=tree["tag"].decode(), views=8)


def main():
    """Keep source decisions and matching local outcomes in separate CSV files."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("layerfs", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir()
    with tempfile.TemporaryDirectory(dir=args.output) as folder:
        row = lifecycle(args.layerfs.resolve(strict=True), Path(folder).resolve())
    with (args.output / "lifecycle.csv").open("x") as output:
        writer = csv.DictWriter(output, fieldnames=list(row), lineterminator="\n")
        writer.writeheader()
        writer.writerow(row)
    cases = {}
    with (args.output / "layerfs.csv").open("x") as upstream:
        for reverse in (0, 1):
            for strict in (0, 1):
                with tempfile.TemporaryDirectory(dir=args.output) as folder:
                    row = reference(args.layerfs.resolve(strict=True), Path(folder).resolve(), reverse, strict)
                if not cases:
                    writer = csv.DictWriter(upstream, fieldnames=list(row), lineterminator="\n")
                    writer.writeheader()
                writer.writerow(row)
                upstream.flush()
                cases[reverse, strict] = row
    with (args.output / "strata.csv").open("x") as output:
        for layout in ("single", "shared"):
            env = {**os.environ, "STRATA_TEST_BACKEND": "default"}
            for key in ("STRATA_TEST_WORKSPACES", "STRATA_TEST_LEGACY"):
                env.pop(key, None)
            if layout == "shared":
                env["STRATA_TEST_WORKSPACES"] = "1"
            result = subprocess.run([args.binary.resolve(strict=True)], env=env, text=True,
                                    stdout=subprocess.PIPE, check=True, timeout=180)
            seen = set()
            for row in csv.DictReader(io.StringIO(result.stdout)):
                identity = tuple(int(row[k]) for k in ("reverse", "strict", "pruned"))
                if identity in seen or identity[-1] not in (0, 1):
                    raise ValueError(row)
                seen.add(identity)
                row["layerfs_tag"] = cases[identity[:2]]["tag"]
                row["layout"] = layout
                if row["tag"] != row["layerfs_tag"] or row["expected_base"] != row["actual_base"]:
                    raise ValueError(row)
                if not output.tell():
                    writer = csv.DictWriter(output, fieldnames=list(row), lineterminator="\n")
                    writer.writeheader()
                writer.writerow(row)
            if len(seen) != 8:
                raise ValueError(seen)
    print("5 LayerFS histories, 33 exported views and 18 Strata replays passed")


if __name__ == "__main__":
    main()
