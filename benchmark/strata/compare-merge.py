"""Compare byte-for-byte branch results from isolated LayerFS and Strata stores."""

import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import random
import subprocess
import tempfile


def fixtures(trials):
    """Exercise the format boundary, competing edits, destination rules and random line edits."""
    text = (b"a\nx\nb\n", b"A\nx\nb\n", b"a\nx\nB\n")
    yield "by-content", "file.mp4", text, {}
    yield "adjacent", "f", (b"a\nb", b"A\nb", b"a\nB"), {}
    yield "insert-delete", "f", (b"a\nx\nb\nz", b"intro\na\nx\nb\nz", b"a\nx\nz"), {}
    yield "line-endings", "f", (b"a\r\nx\r\nb\r\n", b"A\r\nx\r\nb\r\n", b"a\r\nx\r\nb"), {}
    yield "nul", "f", tuple(x + b"\0" for x in text), {}
    yield "invalid-utf8", "f", tuple(b"\xff" + x for x in text), {}
    yield "controls", "f", tuple(b"\x01" + x for x in text), {}
    yield "last-newline", "f", (b"a\nx\nb", b"A\nx\nb", b"a\nx\nb\n"), {}
    yield "same-binary", "f", (b"x\0", b"ab\0", b"ab\0"), {}
    yield "one-binary", "f", (b"x\0", b"x\0", b"ab\0"), {}
    yield "delete-modify", "f", (b"x\0", None, b"ab\0"), {}
    yield "modify-delete", "f", (b"x\0", b"ab\0", None), {}
    yield "both-delete", "f", (b"x\0", None, None), {}
    yield "both-new", "f", (None, b"abc", b"def"), {}
    yield "empty-base", "f", (b"", b"abc", b"def"), {}
    yield "empty-result", "f", (b"x\0", b"", b""), {}
    yield "multi-page", "f.mp4", (bytes(196608), b"a" + bytes(196607), bytes(196607) + b"b"), {}
    for delta in (0, 1):
        data = tuple(x + b"a" * (1048576 - len(x) + delta) for x in text)
        yield f"boundary-{delta}", "f", data, {}
    long = [str(i).encode() for i in range(4096)]
    yield "many-lines", "f", tuple(b"\n".join(rows) for rows in (
        long, [b"start"] + long[1:], long[:-1] + [b"last"],
    )), {}
    for i, rule in enumerate((b"*.bin", b"*.bin\n!file.*", b"**/f?le.bin", b"/file.bin",
                              b"*.bin # comment", b"%include .rules\n!tmp", b"*.*\n!**/fi*")):
        yield f"lww-{i}", "file.bin", (b"base\0", b"a\0", b"b\0"), {
            ".lww": rule, ".rules": b"%include .lww\n# nested\n*.bin\n",
        }
    rng = random.Random(335771)
    for i in range(trials):
        source = [rng.choice([b"a", b"a", b"b", b"c", b"", b"d"]) for _ in range(rng.randrange(4, 60))]
        versions = [b"\n".join(source)]
        for side in (b"x", b"y"):
            rows = source[:]
            for _ in range(rng.randrange(1, 8)):
                k = rng.randrange(len(rows) + 1)
                rows[k:k + rng.randrange(3)] = [side] * rng.randrange(3)
            versions.append(b"\n".join(rows))
        yield f"seed-335771-{i}", "file", tuple(versions), {}


def read(path):
    """Preserve the difference between a missing file and a zero-length file."""
    return path.read_bytes() if path.exists() else None


def compare(root, strata, layer, label, name, revisions, rules):
    """Execute the public branch operations and export the resulting destination."""
    source = root / "source"
    source.mkdir()
    env = {**os.environ, "LAYERFS_ROOT": str(root / "home"), "LAYERFS_CALLER": "strata-check",
           "STRATA_TEST_BACKEND": "default"}
    env.pop("LAYERFS_HOME", None)

    def call(*args, data=None, merge=False):
        """Accept only a successful call or a branch conflict on the disputed path."""
        proc = subprocess.run([layer, *args, "--json"], cwd=root, env=env, input=data,
                              capture_output=True, check=False)
        result = json.loads(proc.stdout or proc.stderr)
        if proc.returncode and not (merge and result.get("error") == "Conflict"):
            raise RuntimeError((args, result))
        return result

    original, left, right = revisions
    (source / "initial").write_bytes(b"base")
    if original is not None:
        (source / name).write_bytes(original)
        (root / "base").write_bytes(original)
    for key, value in rules.items():
        (root / key).write_bytes(value)
        (source / key).write_bytes(value)
    call("store", "create", "s")
    call("project", "init", "s/p", source)
    for branch, contents in (("left", left), ("right", right)):
        call("branch", "fork", "s/p", branch)
        if contents is not None:
            (root / branch).write_bytes(contents)
            if contents != original:
                call("file", "write", "s/p", branch, "/" + name, data=contents)
        elif original is not None:
            call("file", "rm", "s/p", branch, "/" + name)
        call("file", "write", "s/p", branch, "/" + branch, data=branch.encode())
    before = call("branch", "get", "s/p", "left")["commit"]
    result = call("branch", "merge", "s/p", "left", "right", merge=True)
    status = "conflict" if result.get("error") == "Conflict" else "clean"
    if status == "conflict" and (result.get("conflicts") != ["/" + name] or
                                 call("branch", "get", "s/p", "left")["commit"] != before):
        raise RuntimeError((label, result))
    call("project", "export", "s/p", root / "out", "--branch", "left")
    reference = read(root / "out" / name)
    observed, overwritten = subprocess.check_output(
        [strata, "sample", root, name], env=env, text=True,
    ).strip().split(",")
    actual = read(root / "actual")
    matches = status == observed and reference == actual and len(result.get("overwritten", [])) == int(overwritten)
    if status == "conflict":
        matches = matches and reference == left
    return (label, status, observed, len(result.get("overwritten", [])), overwritten,
            hashlib.sha256(reference).hexdigest() if reference is not None else "absent",
            hashlib.sha256(actual).hexdigest() if actual is not None else "absent",
            "pass" if matches else "FAIL")


def main():
    """Write the full comparison and fail for any different outcome."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("strata", type=Path)
    parser.add_argument("layerfs", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--random", type=int, default=128)
    args = parser.parse_args()
    failures = []
    with args.output.open("x", newline="") as report:
        rows = csv.writer(report, lineterminator="\n")
        rows.writerow(("case", "layerfs", "strata", "lf_overwritten", "overwritten",
                       "lf_sha256", "sha256", "outcome"))
        for sample in fixtures(args.random):
            with tempfile.TemporaryDirectory() as folder:
                row = compare(Path(folder), args.strata.resolve(), args.layerfs.resolve(), *sample)
                rows.writerow(row)
                report.flush()
                if row[-1] != "pass":
                    failures.append(sample[0])
    if failures:
        raise SystemExit(f"Different results in {failures}")


if __name__ == "__main__":
    main()
