"""Build once, run Parallix smoke checks and compare seeded stress batches with Warp 1.20.1 CPU."""

import argparse
import csv
import re
import os
from pathlib import Path
import runpy
import secrets
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
# The scalar and shaped workloads deliberately straddle workgroup and buffer boundaries.
CASES = (("particles", 215215, 190721), ("adversarial", 4097, 190721),
         ("adversarial", 16385, 352943), ("uniform", 257, 12001),
         ("uniform", 4097, 12001), ("uniform", 16385, 12001),
         ("grid", 4097, 12001), ("grid", 16385, 29273),
         ("adversarial", 65536, 17179869), ("uniform", 65535, 319017),
         ("rigid", 65536, 41717))


def invoke(command, log, env, *, stdin=None):
    """Keep build and test output separate so each log contains exactly one run."""
    # A compiler can write diagnostics while the test is streaming a long trace.
    # Sharing a file descriptor can split a single result in the middle of a word.
    diagnostics = log.with_suffix(".stderr")
    with log.open("wb") as output, diagnostics.open("wb") as errors:
        result = subprocess.run(command, env=env, stdin=stdin, stdout=output, stderr=errors)
    if diagnostics.stat().st_size == 0:
        diagnostics.unlink()
    if result.returncode:
        raise RuntimeError(f"{command[0]} failed with exit code {result.returncode}, "
                           f"see {log} and its stderr file if present")


def stream_fixture(command, run, name, logs, env):
    """Pipe only binary fixture bytes. Require both the producer and the replay to pass."""
    read, write = os.pipe()
    report = logs / f"{name}-reference.log"
    with os.fdopen(read, "rb") as reader, os.fdopen(write, "wb") as writer, report.open("wb") as log:
        # Keep Warp compiler messages out of the binary stream.
        with subprocess.Popen([*command, "--output-fd", str(write)], env=env,
                              stdout=log, stderr=subprocess.STDOUT, pass_fds=(write,)) as producer:
            writer.close()
            try:
                invoke(run, logs / f"{name}.log", dict(env, PARALLIX_WARP_STRESS="-"), stdin=reader)
            finally:
                # Release a producer blocked in write if launching the consumer failed.
                reader.close()
            if producer.wait():
                raise RuntimeError(f"Warp reference generation failed, see {report}")


def cases(env, replay):
    """Use fresh seeds by default. A portable replay must match the entire pinned schedule."""
    if replay:
        with (HERE / "stress-reference.csv").open(encoding="ascii", newline="") as stream:
            rows = list(csv.DictReader(stream))
        schedule = [(row["kind"], int(row["lanes"]), int(row["seed"])) for row in rows]
        if (schedule[:len(CASES)] != list(CASES)
                or [(kind, n) for kind, n, _ in schedule[len(CASES):]] !=
                [(kind, 1_000_000) for kind in ("integer", "atomic", "float16", "combo", "feedback")]):
            raise ValueError("Unexpected stress replay schedule")
        if any(not 0 <= seed < 2**32 for _, _, seed in schedule):
            raise ValueError("Out-of-range stress replay seed")
        return schedule, {key: (int(row["bytes"]), row["sha256"]) for key, row in zip(schedule, rows)}

    schedule = list(CASES)
    for kind in ("integer", "atomic", "float16", "combo", "feedback"):
        key = f"PARALLIX_{kind.upper()}_SEED"
        schedule.append((kind, 1_000_000, int(env[key]) if key in env else secrets.randbits(32)))
    return schedule, {}


def fixture_identity(path, expected=None):
    """Check the Warp-generated workload bytes independently of device comparisons."""
    lines = [line for line in path.read_text(encoding="utf-8").splitlines()
             if line.startswith("PARALLIX_FIXTURE,")]
    if len(lines) != 1 or not re.fullmatch(r"PARALLIX_FIXTURE,[1-9][0-9]*,[a-f0-9]{64}", lines[0]):
        raise ValueError(f"Missing or malformed fixture identity in {path}")
    _, size, checksum = lines[0].split(",")
    actual = int(size), checksum
    if expected is not None and expected != actual:
        raise ValueError(f"Warp reference bytes differ in {path}, expected {expected}, got {actual}")
    return actual


def run_suite(logs, cpu_only=False, replay=False):
    """Run inside run-clean so temporary binaries, shaders and reference files are removed."""
    audit = runpy.run_path(str(HERE / "audit.py"))
    scratch = Path(os.environ["NXR_TEST_RUN_DIR"])
    env = dict(os.environ, PARALLIX_COVERAGE="1", PARALLIX_BITS="1")
    env.pop("PARALLIX_WARP_STRESS", None)
    env.setdefault("WARP_CACHE_PATH", str(scratch / "warp-cache"))
    python = [sys.executable, "-I"]
    targets = ["parallix_test"] if cpu_only else ["parallix_simple", "parallix_test"]
    for target in targets:
        print(f"Building {target}", flush=True)
        invoke(["xmake", "build", target], logs / f"build-{target}.log", env)
    if not cpu_only:
        invoke(["xmake", "run", "parallix_simple"], logs / "simple.log", env)
    normal = logs / "smoke.log"
    run = ["xmake", "run", "parallix_test"]
    failures = []
    devices = set()
    try:
        print("Checking local CPU against the portable reference" if cpu_only
              else "Running general and tensor smoke checks", flush=True)
        invoke(run, normal, env)
        if audit["compare"]([normal], False, warp_only=True):
            raise ValueError(f"Smoke comparison failed, see {normal}")
        audit["producers"](normal, logs / "producers.csv")
        devices = {(name, int(index)) for name, index, _ in audit["streams"](normal)[0]}
        if cpu_only:
            if devices != {("CPU", 0)}:
                raise ValueError("Unexpected additional adapter in CPU-only run")
            audit["gaps"](normal)
            if not replay:
                return 0
        invoke([*python, HERE / "audit.py", "--gaps", normal, "--inventory", logs / "inventory.csv",
                "--sample-log", normal, "--registration-gaps", logs / "registration-gaps.csv",
                "--missing-samples", logs / "missing-samples.csv"],
               logs / "inventory.log", env)
    except (RuntimeError, ValueError, OSError) as error:
        if cpu_only:
            print(error, file=sys.stderr)
            return 1
        failures.append(str(error))

    # Dedicated devices already ran the dense probes. Require the same set of
    # general adapters in every subsequent batch, including every ordinal.
    for name in ("OPENVINO", "MPS_GRAPH", "CORE_ML", "BNNS"):
        env.pop("PARALLIX_TEST_" + name, None)
    fixture = scratch / "reference.bin"
    words = 0
    schedule, pinned = cases(env, replay)
    identities = []
    for kind, lanes, seed in schedule:
        name = f"{kind}-{lanes}-{seed}"
        print(f"Running {name}", flush=True)
        log = logs / f"{name}.log"
        if kind == "particles":
            producer = [HERE / "particle-reference.py"]
        elif kind == "feedback":
            producer = [HERE / "combo-reference.py", "--feedback", normal, "--stress", str(lanes)]
        elif kind in ("rigid", "combo", "integer", "atomic", "float16"):
            producer = [HERE / f"{kind}-reference.py", "--stress", str(lanes)]
        else:
            producer = [HERE / "linear-reference.py", "--stress", str(lanes), "--distribution", kind]
        try:
            command = [*python, *producer, "--seed", str(seed)]
            if env.get("PARALLIX_STRESS_MEMORY") == "1":
                stream_fixture(command, run, name, logs, env)
            else:
                fixture.unlink(missing_ok=True)
                invoke([*command, "--output", fixture], logs / f"{name}-reference.log", env)
                invoke(run, log, dict(env, PARALLIX_WARP_STRESS=str(fixture)))
            key = kind, lanes, seed
            identity = fixture_identity(logs / f"{name}-reference.log", pinned.get(key))
            identities.append((*key, *identity))
            observed = audit["stress_samples"]([log], (seed, lanes, kind))
            if devices and observed != devices:
                raise ValueError(f"Device set changed in {log}, difference {observed ^ devices}")
            words += lanes * audit["STRESS_WIDTHS"][kind]
        except (RuntimeError, ValueError, OSError) as error:
            failures.append(f"{name} {error}")
    if failures:
        print("\n".join(failures), file=sys.stderr)
        return 1
    with (logs / "stress-reference.csv").open("w", encoding="ascii", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("kind", "lanes", "seed", "bytes", "sha256"))
        writer.writerows(identities)
    print(f"Passed {len(schedule)} batches on {len(devices)} general adapters, "
          f"{words:,} stress words per adapter")
    return 0


def main():
    """Use a fresh evidence folder and forward xmake configuration after the separator."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--logs", type=Path, help="Parent directory for a new log directory")
    parser.add_argument("--memory", action="store_true",
                        help="Stream fixtures to RAM on POSIX hosts")
    parser.add_argument("--replay", action="store_true",
                        help="Reproduce all pinned Warp stress inputs and outputs, checking their checksums")
    parser.add_argument("--cpu-only", action="store_true",
                        help="Check only CPU, no Warp install required unless adding --replay")
    parser.add_argument("--selected", action="store_true",
                        help="Use CPU, available asm JIT and explicit PARALLIX_TEST_* devices")
    parser.add_argument("--worker", type=Path, help=argparse.SUPPRESS)
    parser.add_argument("config", nargs=argparse.REMAINDER, help="xmake options after --")
    args = parser.parse_args()
    if args.worker:
        if not os.environ.get("NXR_TEST_RUN_DIR"):
            parser.error("The worker requires benchmark/run-clean.py")
        return run_suite(args.worker, args.cpu_only, args.replay)
    if args.logs:
        args.logs.mkdir(parents=True, exist_ok=True)
    logs = Path(tempfile.mkdtemp(prefix="parallix-smoke-", dir=args.logs)).resolve()
    print(f"Evidence in {logs}", flush=True)
    options = args.config[1:] if args.config[:1] == ["--"] else args.config
    env = os.environ.copy()
    if args.memory:
        if os.name != "posix":
            parser.error("--memory requires POSIX")
        env["PARALLIX_STRESS_MEMORY"] = "1"
    if args.cpu_only:
        for flag in list(env):
            if flag.startswith("PARALLIX_TEST_") or flag == "PARALLIX_BENCHMARK":
                env.pop(flag)
        env["PARALLIX_TEST_CPU_ONLY"] = "1"
    elif not args.selected:
        env["PARALLIX_TEST_ALL"] = "1"
    else:
        env.pop("PARALLIX_TEST_ALL", None)
    command = [sys.executable, "-I", HERE.parent / "run-clean.py", "--parallix_only=y", *options,
               "--", sys.executable, "-I", HERE / "smoke.py", "--worker", logs]
    if args.cpu_only:
        command.append("--cpu-only")
    if args.replay:
        command.append("--replay")
    return subprocess.call(command, env=env)


if __name__ == "__main__":
    raise SystemExit(main())
