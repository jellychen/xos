"""Compare publication identity, retry and merge outcomes against a real LayerFS store."""

import argparse
import csv
import io
import os
from pathlib import Path
import runpy
import subprocess
import tempfile


WORKSPACE = runpy.run_path(str(Path(__file__).with_name("compare-publication.py")))["workspace"]
CHECKS = ("fork_at_layer", "refuse_self", "refuse_into_main", "created_clone", "exact_publish")


def require(condition, context):
    """Preserve failing decisions even if Python optimization is enabled."""
    if not condition:
        raise ValueError(context)


def reference(cli, path):
    """Publish A, B, the original A from a different branch, and one new child of B."""
    request, root = WORKSPACE(cli, path)
    a = request("file write", "a", "/tag", data=b"v1")["commit"]
    request("branch fork", "copy", "a")
    b = request("file write", "b", "/other", data=b"B")["commit"]
    first = request("branch publish", "a")["commit"]
    no_op = request("branch publish", "copy")
    require(no_op["unchanged"] and no_op["commit"] == first, no_op)
    second = request("branch publish", "b", "--force")["commit"]
    third = request("branch publish", "copy", "--force")["commit"]
    require(len({first, second, third}) == 3, "reused layer")
    c = request("file write", "b", "/c", data=b"C")["commit"]
    forked = request("branch fork", "historical", "main", "--at", first)
    require(forked["commit"] == first, forked)
    request("branch fork", "unrelated", "a", "--at", first, error="NotFound")
    request("branch fork", "future", "historical", "--at", third, error="NotFound")
    request("branch fork", "main", error="InvalidInput")
    request("branch publish", "historical", "--at", first, error="InvalidInput")
    request("branch publish", "historical", "--at", a, error="Conflict")
    request("branch merge", "b", "b", "--into", "bad", error="InvalidInput")
    request("branch merge", "b", "b", error="InvalidInput")
    request("branch merge", "a", "b", "--into", "main", error="InvalidInput")
    request("branch get", "bad", error="NotFound")
    request("branch fork", "current")
    clone = request("branch merge", "current", "a", "--into", "clone")
    require(clone["fast_forward"] and not clone["unchanged"] and clone["commit"] == third, clone)
    older = request("branch merge", "current", "historical")
    require(older["unchanged"] and older["merge_base"] == first and older["commit"] == third, older)
    newer = request("branch merge", "historical", "current")
    require(newer["fast_forward"] and newer["merge_base"] == first and newer["commit"] == third, newer)
    request("branch merge", "historical", "b", "--expected", first, error="Conflict")
    request("branch publish", "b", "--force", "--expected", first, error="Conflict")
    require(request("branch get", "main")["commit"] == third, "stale CAS changed main")
    fourth = request("branch publish", "b", "--force", "--expected", third)["commit"]
    for name, commit, layer in (("a", a, first), ("b", b, second), ("copy", a, third), ("b", c, fourth)):
        reply = request("branch publish", name, "--at", commit, "--force", "--expected", first)
        require(reply["unchanged"] and reply["commit"] == layer, reply)
        require(request("branch get", "main")["commit"] == fourth, reply)
    images = [(root, {"tag": b"v0"}), (first, {"tag": b"v1"}),
              (second, {"other": b"B", "tag": b"v0"}), (third, {"tag": b"v1"}),
              (fourth, {"other": b"B", "tag": b"v0", "c": b"C"})]
    for index, (commit, tree) in enumerate(images):
        folder = path / f"image-{index}"
        reply = request("project export", folder, "--branch", "main", "--at", commit)
        actual = {f.name: f.read_bytes() for f in folder.iterdir()}
        require(actual == tree and reply["commit"] == commit, (tree, actual))
    return dict(root=root, a=a, b=b, first=first, second=second, third=third, fourth=fourth,
                **dict.fromkeys(CHECKS, "1"))


def main():
    """Keep the upstream node ids alongside both local layouts and compare decisions."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("layerfs", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir()
    with tempfile.TemporaryDirectory(dir=args.output) as folder:
        expected = reference(args.layerfs.resolve(strict=True), Path(folder).resolve())
    with (args.output / "layerfs.csv").open("x") as logs:
        writer = csv.DictWriter(logs, fieldnames=list(expected), lineterminator="\n")
        writer.writeheader()
        writer.writerow(expected)
    for layout in ("single", "shared"):
        env = {k: v for k, v in os.environ.items() if not k.startswith("STRATA_TEST_")}
        env["STRATA_TEST_BACKEND"] = "default"
        if layout == "shared":
            env["STRATA_TEST_WORKSPACES"] = "1"
        reply = subprocess.run([args.binary.resolve(strict=True)], env=env, text=True,
                               timeout=120, check=True, stdout=subprocess.PIPE)
        (args.output / f"{layout}.csv").write_text(reply.stdout)
        row, = csv.DictReader(io.StringIO(reply.stdout))
        require(all(row[key] == expected[key] for key in CHECKS), row)
    print("Four layers, five exported views, four original receipts and two local layouts passed")


if __name__ == "__main__":
    main()
