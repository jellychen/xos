"""Replay two-sided namespace edits, then check every visible byte and conflict path."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile


BASE = {
    "/docs": None,
    "/docs/draft": b"a\nb\nc\n",
    "/docs/keep": b"keep",
    "/docs/sub": None,
    "/docs/sub/in": b"in",
    "/other": b"root",
}


def cases():
    """Exercise both source orders, including moves that change multiple path bindings."""
    move = ("mv", "/docs/draft", "/new")
    folder = ("mv", "/docs", "/next")
    add = ("write", "/docs/more", b"more")
    edit = ("write", "/docs/draft", b"a\nb\nC\n")
    remove = ("rm", "/docs/draft")
    drop = ("rm", "/docs", "--recursive")
    first = ("write", "/new", b"A\nb\nc\n")
    second = ("write", "/new", b"a\nb\nC\n")
    replace = ("write", "/docs", b"hello")
    fixtures = {
        "file-edit": ([move], [edit]),
        "file-two-names": ([move], [("mv", "/docs/draft", "/third")]),
        "file-delete": ([move], [remove]),
        "file-two-names-edited": ([move, first], [("mv", "/docs/draft", "/third"),
                                                 ("write", "/third", second[2])]),
        "file-two-names-conflict": ([move, first], [("mv", "/docs/draft", "/third"),
                                                   ("write", "/third", b"totally")]),
        "file-collision": ([move], [("write", "/new", b"hello")]),
        "file-text": ([move, first], [edit]),
        "file-same-move-text": ([move, first], [move, second]),
        "file-same-move": ([move], [move, second]),
        "file-text-overlap": ([move, ("write", "/new", b"x\n")], [edit]),
        "file-binary-overlap": ([move, ("write", "/new", b"x\0")],
                                [("write", "/docs/draft", b"y\0")]),
        "folder-add": ([folder], [add]),
        "folder-edit": ([folder], [edit]),
        "folder-delete-all": ([folder], [drop]),
        "folder-edit-delete": ([folder, ("write", "/next/draft", first[2])], [remove]),
        "folder-delete-child": ([folder], [remove]),
        "folder-delete-add": ([drop], [add]),
        "folder-delete-edit": ([drop], [edit]),
        "folder-delete-extract": ([drop], [move]),
        "folder-two-names": ([folder], [("mv", "/docs", "/third")]),
        "folder-extract": ([folder], [("mv", "/docs/keep", "/third")]),
        "folder-replace-add": ([drop, replace], [add]),
        "folder-same-replace": ([drop, replace], [drop, replace]),
        "folder-delete-nested-add": ([drop], [("write", "/docs/sub/empty", b"")]),
        "folder-add-nested": ([folder], [("write", "/docs/sub/part", b"bin\0ary")]),
        "folder-recreate": ([folder, ("mkdir", "/docs"), ("write", "/docs/local", b"ok")],
                            [add]),
        "folder-two-steps": ([folder, ("mv", "/next", "/third")], [add, remove]),
        "folder-content": ([folder, ("write", "/next/draft", first[2])], [edit, add]),
        "folder-duplicate-add": ([folder, ("write", "/next/more", b"local")], [add]),
        "parallel-directories": ([("mkdir", "/shared"), ("write", "/shared/a", b"1")],
                                 [("mkdir", "/shared"), ("write", "/shared/b", b"2")]),
    }
    for name, pair in fixtures.items():
        yield name + "-forward", pair
        yield name + "-reverse", pair[::-1]


def apply(tree, edits, program):
    """Keep a plain path-to-bytes map independent of both engines, including empty folders."""
    for action, path, *args in edits:
        if action == "write":
            tree[path] = args[0]
            program.append(f"write {path} {args[0].hex() or '-'}")
        elif action == "mkdir":
            tree[path] = None
            program.append(f"mkdir {path}")
        else:
            affected = [p for p in tree if p == path or p.startswith(path + "/")]
            if not affected:
                raise ValueError((action, path))
            if action == "mv":
                program.append(f"mv {path} {args[0]}")
                for old in affected:
                    tree[args[0] + old[len(path):]] = tree.pop(old)
            else:
                for old in sorted(affected, reverse=True):
                    kind = "rmdir" if tree.pop(old) is None else "rm"
                    program.append(f"{kind} {old}")
    program.append("commit")


def digest(tree):
    """Record a reproducible fingerprint after exact map comparisons."""
    items = [(p, None if v is None else v.hex()) for p, v in sorted(tree.items())]
    return hashlib.sha256(json.dumps(items, separators=(",", ":")).encode()).hexdigest()


def reference(layer, root, actions):
    """Use a new LayerFS store, with no inherited database or CLI home."""
    env = {**os.environ, "LAYERFS_ROOT": str(root / "home"), "LAYERFS_CALLER": "strata-check"}
    env.pop("LAYERFS_HOME", None)

    def call(*args, data=None):
        """Only a reported merge conflict may return a nonzero exit code."""
        proc = subprocess.run([layer, *args, "--json"], cwd=root, env=env, input=data,
                              capture_output=True, check=False)
        result = json.loads(proc.stdout or proc.stderr)
        if proc.returncode and not ("merge" in args and result.get("error") == "Conflict"):
            raise RuntimeError((args, result))
        return result

    for path, data in BASE.items():
        entry = root / "source" / path[1:]
        if data is None:
            entry.mkdir(parents=True)
        else:
            entry.write_bytes(data)
    call("store", "create", "s")
    call("project", "init", "s/p", root / "source")
    for side, edits in actions.items():
        call("branch", "fork", "s/p", side)
        for action, path, *args in edits:
            if action == "write":
                call("file", action, "s/p", side, path, data=args[0])
            else:
                call("file", action, "s/p", side, path, *args)
    before = call("branch", "get", "s/p", "left")["commit"]
    result = call("branch", "merge", "s/p", "left", "right")
    conflict = result.get("error") == "Conflict"
    if conflict and call("branch", "get", "s/p", "left")["commit"] != before:
        raise RuntimeError("Reference changed destination during conflict")
    output = root / "out"
    call("project", "export", "s/p", output, "--branch", "left")
    tree = {"/" + str(f.relative_to(output)): f.read_bytes() if f.is_file() else None
            for f in output.rglob("*")}
    return "conflict" if conflict else "clean", sorted(result.get("conflicts", [])), tree


def compare(strata, layer, fixture):
    """Validate history, inactive destination, projection and rollback in both layouts."""
    label, pair = fixture
    program = []
    apply({}, [("mkdir", p) if v is None else ("write", p, v) for p, v in BASE.items()], program)
    inputs = {"base": BASE, "rollback": BASE}
    actions = {}
    for side, edits in zip(("left", "right"), pair):
        actions[side] = edits + [("write", "/" + side, side.encode())]
        inputs[side] = BASE.copy()
        apply(inputs[side], actions[side], program)
    inputs["active"] = inputs["right"]
    with tempfile.TemporaryDirectory() as folder:
        status, paths, expected = reference(layer, Path(folder), actions)
    if status == "conflict" and expected != inputs["left"]:
        raise RuntimeError((label, "Reference did not preserve left"))
    result = []
    for layout in ("standalone", "workspace"):
        env = {**os.environ, "STRATA_TEST_BACKEND": "default"}
        env.pop("STRATA_TEST_WORKSPACES", None)
        env.pop("STRATA_TEST_LEGACY", None)
        if layout == "workspace":
            env["STRATA_TEST_WORKSPACES"] = "1"
        output = subprocess.check_output([strata], input="\n".join(program) + "\n",
                                         env=env, text=True).splitlines()
        observed, count, *reported = output[0].split("\t")
        views = {}
        for line in output[1:]:
            view, name, value = line.split("\t")
            tree = views.setdefault(view, {})
            if name in tree:
                raise RuntimeError((label, view, "Duplicate name", name))
            tree[name] = None if value == "dir" else bytes.fromhex(value)
        changed = [k for k, v in inputs.items() if views.get(k) != v]
        actual = views["merged"]
        changed += [k for k in ("checkout", "restored") if views.get(k) != actual]
        if observed == "conflict" and actual != inputs["left"]:
            changed.append("conflict")
        if expected != actual:
            changed.append("merged")
        if status != observed or sorted(reported) != paths or int(count) != len(paths):
            changed.append("decision")
        result.append((label, layout, status, observed, "|".join(paths), "|".join(sorted(reported)),
                       digest(expected), digest(actual), "|".join(changed) or "pass"))
    oracle = {"status": status, "conflicts": paths, "program": digest({"/": "\n".join(program).encode()}),
              "tree": {p: None if v is None else v.hex() for p, v in expected.items()}}
    return result, oracle


def main():
    """Keep every mismatch visible in the report, and fail if any row differs."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("strata", type=Path)
    parser.add_argument("layerfs", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--oracle", type=Path, help="save the raw LayerFS trees for compound trials")
    args = parser.parse_args()
    corpus = {}
    failures = []
    with args.output.open("x", newline="") as report, ThreadPoolExecutor(args.jobs) as pool:
        rows = csv.writer(report, lineterminator="\n")
        rows.writerow(("case", "layout", "layerfs", "strata", "lf_conflicts", "conflicts",
                       "lf_sha256", "sha256", "outcome"))
        for group, oracle in pool.map(lambda case: compare(args.strata.resolve(), args.layerfs.resolve(),
                                                   case), cases()):
            corpus[group[0][0]] = oracle
            rows.writerows(group)
            report.flush()
            failures.extend(row[:2] for row in group if row[-1] != "pass")
    if args.oracle:
        with args.oracle.open("x") as output:
            json.dump(corpus, output, ensure_ascii=False, indent=2, sort_keys=True)
            output.write("\n")
    if failures:
        raise SystemExit(f"Different results in {failures}")


if __name__ == "__main__":
    main()
