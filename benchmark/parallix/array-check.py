"""Build, run or independently verify typed searches and narrow atomic reductions."""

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
SEARCH = AUDIT["SEARCH"]
BACKENDS = AUDIT["BACKENDS"]
FIXTURES = (
    ("search", "search", (), "447f1da07cd2cd7898c94a28603cdb7056c36b2c59d8ad330d0f1ae954a0854e"),
    ("atomic16", "atomic16", (), "baf254df71b709ce7b55d7daef340973b8793a3423d0fa99abb055f68bd15714"),
    ("search-large", "search", ("--lanes", "87383", "--seed", "3004240411"),
     "290950c48f3307843c238437d05fef8d4da7b2b0fecca0e03911652eba3a1b44"),
    ("atomic16-alt", "atomic16", ("--seed", "147956921"),
     "ea26b9bf92171486245d739565e7f5c1cbdd00d9fce333dc7dfb88af99879a6f"),
)
GENERIC = (
    ("search-generic", "search", ("--generic", "--seed", str(SEARCH["GENERIC_SEED"])), SEARCH["GENERIC_DIGEST"]),
    ("search-generic-large", "search",
     ("--generic", "--lanes", str(SEARCH["STRESS_LANES"]), "--seed", str(SEARCH["GENERIC_STRESS_SEED"])),
     SEARCH["GENERIC_STRESS_DIGEST"]),
)


def check(root, stress, require, generic, *, dual=True):
    """Require CPU-first device order, every observed word and all counter summaries."""
    roster = SEARCH["verify"](root / "search.log", (), BACKENDS)
    missing = set(require) - {name for name, _ in roster}
    if missing:
        raise ValueError(f"Missing adapters {sorted(missing)}")
    if SEARCH["verify_atomics"](root / "atomic16.log", roster, BACKENDS, dual=dual) != roster:
        raise ValueError("Mismatched atomic16 devices")
    if stress:
        large = SEARCH["verify"](root / "search-large.log", roster, BACKENDS,
                                 lanes=SEARCH["STRESS_LANES"], seed=SEARCH["STRESS_SEED"])
        other = SEARCH["verify_atomics"](root / "atomic16-alt.log", roster, BACKENDS, 147956921, dual=dual)
        if large != roster or other != roster:
            raise ValueError("Mismatched stress devices")
    if generic:
        if SEARCH["verify"](root / "search-generic.log", roster, BACKENDS, generic=True) != roster:
            raise ValueError("Mismatched generic search devices")
        if stress and SEARCH["verify"](root / "search-generic-large.log", roster, BACKENDS, generic=True,
                                       lanes=SEARCH["STRESS_LANES"], seed=SEARCH["GENERIC_STRESS_SEED"]) != roster:
            raise ValueError("Mismatched generic stress devices")
    words = 5898240 * (4 if dual else 1)
    for name, index in roster:
        if generic:
            total = 23901 + (8126619 if stress else 0)
            print(f"{name}[{index}] 0/{total} generic search words unequal")
        print(f"{name}[{index}] 0/23901 search words (raw), 0/{words} atomic16 words (counters) unequal")
        if stress:
            print(f"{name}[{index}] 0/8126619 search words, 0/{words} atomic16 words (counters) unequal")


def run(args, tmp):
    """Compare each regenerated reference with its pinned digest before device execution."""
    root = args.output
    root.mkdir(parents=True, exist_ok=True)
    if any(root.iterdir()):
        raise ValueError("Use an empty report directory")
    os.environ.setdefault("WARP_CACHE_PATH", str(tmp / "cache"))
    for target in ("parallix_search", "parallix_atomic16"):
        subprocess.run(["xmake", "build", target], check=True)
    fixtures = FIXTURES if args.stress else FIXTURES[:2]
    if args.generic:
        fixtures += GENERIC if args.stress else GENERIC[:1]
    for key, family, flags, expected in fixtures:
        path = tmp / key
        source = HERE / (family + "-reference.py")
        subprocess.run([sys.executable, "-I", source, "--output", path, *flags], check=True)
        with path.open("rb") as stream:
            digest = sha256()
            for chunk in iter(lambda: stream.read(1 << 20), b""):
                digest.update(chunk)
        if digest.hexdigest() != expected:
            raise ValueError(f"Warp CPU reference changed for {key}: {digest.hexdigest()}")
        with (root / (key + ".log")).open("x", encoding="utf-8") as stream:
            subprocess.run(["xmake", "run", "parallix_" + family, args.mode, path], stdout=stream, check=True)
        path.unlink()
    check(root, args.stress, args.require, args.generic)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    io = parser.add_mutually_exclusive_group(required=True)
    io.add_argument("--output", type=Path, help="Generate a fresh report in an empty directory")
    io.add_argument("--check", type=Path, help="Recheck report files without Warp or xmake")
    parser.add_argument("--mode", choices=("cpu", "all"), default="cpu")
    parser.add_argument("--generic", action="store_true", help="Also pin and check both generic search registrations")
    parser.add_argument("--stress", action="store_true", help="Run 1,048,596 extra probes and a second atomic seed")
    parser.add_argument("--require", action="append", choices=sorted(BACKENDS), default=[])
    parser.add_argument("config", nargs=argparse.REMAINDER, help="Build options after --")
    parser.add_argument("--legacy", action="store_true", help="Check archived single-variant atomic logs")
    args = parser.parse_args()
    if args.legacy and not args.check:
        parser.error("--legacy applies only to saved reports")
    try:
        if args.check:
            if args.config:
                parser.error("Build options do not apply to saved reports")
            check(args.check, args.stress, args.require, args.generic, dual=not args.legacy)
            return 0
        parent = os.environ.get("NXR_TEST_RUN_DIR")
        if not parent:
            flags = args.config[1:] if args.config[:1] == ["--"] else args.config
            options = ["--output", str(args.output.resolve()), "--mode", args.mode]
            if args.stress:
                options.append("--stress")
            if args.generic:
                options.append("--generic")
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

