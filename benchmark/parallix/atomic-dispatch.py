"""Reproduce public and explicit Warp atomic dispatch and verify every raw device result."""

import argparse
from hashlib import sha256
import os
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
AUDIT = runpy.run_path(str(HERE / "audit.py"))
LAYOUT = AUDIT["ATOMIC_DISPATCH"]
BACKENDS = AUDIT["BACKENDS"]
ALTERNATE = 3513917057
DIGEST = "8bebdac61d0ed447b4507c2821692dc2250b66a76ca2ebf308de6f3cc4710654"


def check(root, stress, require):
    """Require both batches to cover exactly the same devices."""
    roster = LAYOUT["verify"](root / "dispatch.log", (), BACKENDS)
    missing = set(require) - {name for name, _ in roster}
    if missing:
        raise ValueError(f"Missing adapters {sorted(missing)}")
    cases = LAYOUT["reference"]()
    words = sum(len(row.split(",")) - 2 for row in cases)
    if stress:
        data = (root / "alternate.txt").read_bytes()
        if sha256(data).hexdigest() != DIGEST:
            raise ValueError("Changed alternate atomic dispatch fixture")
        extra = LAYOUT["decode"](data, ALTERNATE)
        if LAYOUT["verify"](root / "alternate.log", roster, BACKENDS, cases=extra) != roster:
            raise ValueError("Changed atomic dispatch adapter roster")
        words += sum(len(row.split(",")) - 2 for row in extra)
    for name, index in roster:
        print(f"{name}[{index}] 0/{words} atomic dispatch words unequal (raw)")


def run(args, tmp):
    """Use separate interpreters so compiled Warp kernels cannot cross selection modes."""
    root = args.output
    root.mkdir(parents=True, exist_ok=True)
    if any(root.iterdir()):
        raise ValueError("Use an empty report directory")
    target = "parallix_atomic_dispatch"
    subprocess.run(["xmake", "build", target], check=True)
    for name in (["dispatch", "alternate"] if args.stress else ["dispatch"]):
        fixed = name == "dispatch"
        seed = LAYOUT["SEED"] if fixed else ALTERNATE
        path = (tmp if fixed else root) / f"{name}.txt"
        public = tmp / f"{name}-public.txt"
        for mode, dest, flags in (("explicit", path, []), ("public", public, ["--public"])):
            command = [sys.executable, "-I", HERE / "atomic-dispatch-reference.py", dest, "--seed", str(seed)]
            with (root / f"{name}-{mode}.log").open("x", encoding="utf-8") as stream:
                env = dict(os.environ, WARP_CACHE_PATH=str(tmp / f"{name}-{mode}"))
                subprocess.run([*command, *flags], env=env, stdout=stream, check=True)
        data = path.read_bytes()
        if public.read_bytes() != data:
            raise ValueError(f"Different public and explicit Warp words for {name}")
        if fixed and data != (HERE / "atomic-dispatch-reference.txt").read_bytes():
            raise ValueError("Changed Warp atomic dispatch reference")
        if not fixed and sha256(data).hexdigest() != DIGEST:
            raise ValueError("Changed alternate atomic dispatch fixture")
        with (root / f"{name}.log").open("x", encoding="utf-8") as stream:
            subprocess.run(["xmake", "run", target, args.mode, path], stdout=stream, check=True)
    check(root, args.stress, args.require)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    io = parser.add_mutually_exclusive_group(required=True)
    io.add_argument("--output", type=Path, help="Generate a fresh report in an empty directory")
    io.add_argument("--check", type=Path, help="Recheck report files without Warp or xmake")
    parser.add_argument("--mode", choices=("cpu", "all"), default="cpu")
    parser.add_argument("--stress", action="store_true", help="Repeat both dispatch paths with independent input and gradient words")
    parser.add_argument("--require", action="append", choices=sorted(BACKENDS), default=[])
    parser.add_argument("config", nargs=argparse.REMAINDER, help="Build options after --")
    args = parser.parse_args()
    try:
        if args.check:
            if args.config:
                parser.error("Build options do not apply to saved reports")
            check(args.check, args.stress, args.require)
            return 0
        parent = os.environ.get("NXR_TEST_RUN_DIR")
        if not parent:
            flags = args.config[1:] if args.config[:1] == ["--"] else args.config
            options = ["--output", str(args.output.resolve()), "--mode", args.mode]
            if args.stress:
                options.append("--stress")
            for name in args.require:
                options.extend(["--require", name])
            return subprocess.call([sys.executable, "-I", HERE.parent / "run-clean.py", "--parallix_only=y",
                                    *flags, "--", sys.executable, "-I", Path(__file__).resolve(), *options])
        with TemporaryDirectory(dir=parent) as tmp:
            run(args, Path(tmp))
    except (OSError, ValueError) as error:
        parser.error(str(error))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

