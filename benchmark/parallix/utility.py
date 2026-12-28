"""Generate and recheck Warp 1.20.1 typed diagnostics, launch coordinates and atomic rejection probes."""

import argparse
import os
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
AUDIT = runpy.run_path(str(HERE / "audit.py"))
LAYOUT = AUDIT["NEAR"]
BACKENDS = AUDIT["BACKENDS"]


def check(root, stress, require, rejections):
    """Require complete transcripts on every requested adapter and report errors separately."""
    cases = LAYOUT["reference"]()
    roster = LAYOUT["verify"](root / "near.log", (), BACKENDS)
    launch = AUDIT["LAUNCH"]
    if launch["verify"](root / "launch.log", roster, BACKENDS) != roster:
        raise ValueError("Changed launch device roster")
    missing = set(require) - {name for name, _ in roster}
    if missing:
        raise ValueError(f"Missing adapters {sorted(missing)}")
    if stress:
        extra = LAYOUT["decode"]((root / "stress.bin").read_bytes(), *LAYOUT["STRESS"])
        if LAYOUT["verify"](root / "stress.log", roster, BACKENDS, cases=extra) != roster:
            raise ValueError("Changed diagnostic device roster")
        cases = cases + extra
    size = sum(int(row.split(",", 4)[3]) for row in cases)
    for name, index in roster:
        print(f"{name}[{index}] 0/{size} near bytes unequal to Warp CPU")
        lanes = sum(launch["prod"](shape) for shape in launch["DOMAINS"])
        wide = name in {"CPU", "CPU JIT", "cpp-jit-llvm"}
        probes = sum(len(rows) for rows in launch["width_records"]()[:2 if wide else 1])
        print(f"{name}[{index}] 0/{2*lanes} block widths unequal across both modes, "
              f"{probes} grouping probes passed")
    if rejections:
        AUDIT["REJECTIONS"]["verify"](root / "rejections")
        print("100 atomic restrictions reproduced, no numerical credit")


def restrictions(root):
    """Keep native diagnostics and graph recording errors distinct from numerical outputs."""
    root.mkdir()
    for name, script, args in (("ranks", "fabric-ranks.py", []), ("views", "atomic-adjoint-views.py", []),
                               ("explicit", "atomic-adjoint-views.py", ["--explicit"])):
        with (root / f"{name}.log").open("x", encoding="utf-8") as stream:
            subprocess.run([sys.executable, "-I", HERE / script, *args], stdout=stream, check=True)
    subprocess.run(["xmake", "build", "parallix_atomic_rejections"], check=True)
    with (root / "graph.log").open("x", encoding="utf-8") as stream:
        subprocess.run(["xmake", "run", "parallix_atomic_rejections"], stdout=stream, check=True)


def run(args, tmp):
    """Regenerate raw inputs and native stdout before comparing either C++ entry point."""
    root = args.output
    root.mkdir(parents=True, exist_ok=True)
    if any(root.iterdir()):
        raise ValueError("Use an empty report directory")
    target = "parallix_near"
    subprocess.run(["xmake", "build", target], check=True)
    for name in (["near", "stress"] if args.stress else ["near"]):
        fixed = name == "near"
        lanes, seed = (LAYOUT["LANES"], LAYOUT["SEED"]) if fixed else LAYOUT["STRESS"]
        path = (tmp if fixed else root) / f"{name}.bin"
        command = [sys.executable, "-I", HERE / "near-reference.py", path,
                   "--lanes", str(lanes), "--seed", str(seed)]
        with (root / f"{name}-warp.log").open("x", encoding="utf-8") as stream:
            env = dict(os.environ, WARP_CACHE_PATH=str(tmp / name))
            subprocess.run(command, env=env, stderr=stream, check=True)
        LAYOUT["decode"](path.read_bytes(), lanes, seed)
        with (root / f"{name}.log").open("x", encoding="utf-8") as stream:
            flags = [] if fixed else ["direct"]
            subprocess.run(["xmake", "run", target, args.mode, path, *flags], stdout=stream, check=True)
    launch = tmp / "launch.txt"
    for name, path, options in (("launch", launch, []),
                                ("launch-blocks", tmp / "blocks.txt", ["--cpu-blocks"]),
                                ("launch-widths", tmp / "widths.txt", ["--widths"])):
        with (root / f"{name}-warp.log").open("x", encoding="utf-8") as stream:
            subprocess.run([sys.executable, "-I", HERE / "launch-reference.py", path, *options],
                           stdout=stream, check=True)
        if path.read_bytes() != (HERE / f"{name}-reference.txt").read_bytes().replace(b"\r\n", b"\n"):
            raise ValueError(f"Changed Warp {name} output")
    subprocess.run(["xmake", "build", "parallix_launch"], check=True)
    with (root / "launch.log").open("x", encoding="utf-8") as stream:
        subprocess.run(["xmake", "run", "parallix_launch", args.mode, launch, tmp / "blocks.txt", tmp / "widths.txt"],
                       stdout=stream, check=True)
    if args.rejections:
        restrictions(root / "rejections")
    check(root, args.stress, args.require, args.rejections)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    io = parser.add_mutually_exclusive_group(required=True)
    io.add_argument("--output", type=Path, help="Generate a fresh report in an empty directory")
    io.add_argument("--check", type=Path, help="Recheck report files without Warp or xmake")
    parser.add_argument("--rejections", action="store_true",
                        help="Also compare 100 atomic errors at graph construction and Warp CPU compilation")
    parser.add_argument("--mode", choices=("cpu", "all"), default="cpu")
    parser.add_argument("--stress", action="store_true", help="Repeat the typed comparison with 65 rows and direct C++ calls")
    parser.add_argument("--require", action="append", choices=sorted(BACKENDS), default=[])
    parser.add_argument("config", nargs=argparse.REMAINDER, help="Build options after --")
    args = parser.parse_args()
    try:
        if args.check:
            if args.config:
                parser.error("Build options do not apply to saved reports")
            check(args.check, args.stress, args.require, args.rejections)
            return 0
        parent = os.environ.get("NXR_TEST_RUN_DIR")
        if not parent:
            flags = args.config[1:] if args.config[:1] == ["--"] else args.config
            options = ["--output", str(args.output.resolve()), "--mode", args.mode]
            if args.rejections:
                options.append("--rejections")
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

