"""Verify the Parallix stress executable rejects malformed fixtures and single-bit errors."""

import os
from pathlib import Path
import runpy
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent


def check(scratch):
    """Generate valid workloads and change one field at a time on disposable copies."""
    reference = scratch / "valid.bin"
    altered = scratch / "altered.bin"
    env = os.environ.copy()
    env.setdefault("WARP_CACHE_PATH", str(scratch / "warp-cache"))

    def execute(path, payload=None):
        """Keep diagnostics separate and compare only complete numeric records."""
        result = subprocess.run(["xmake", "run", "parallix_test"], capture_output=True, input=payload,
                                env=dict(env, PARALLIX_WARP_STRESS=str(path)))
        result.stdout = result.stdout.decode(errors="replace")
        result.stderr = result.stderr.decode(errors="replace")
        return result

    def generate(producer, *flags):
        """Require a passing control before treating any failure as evidence."""
        reference.unlink(missing_ok=True)
        subprocess.run([sys.executable, "-I", HERE / producer, *flags, "--output", reference],
                       env=env, check=True)
        control = execute(reference)
        if control.returncode or "Warp stress mismatched words 0" not in control.stdout.splitlines():
            raise RuntimeError(f"Invalid control workload for {producer}\n{control.stderr}")
        payload = reference.read_bytes()
        if os.name == "posix":
            replay = execute("-", payload)
            def rows(run):
                """Read only numerical summary records."""
                return [line for line in run.stdout.splitlines()
                        if line.startswith(("PARALLIX_WARP_STRESS,", "Warp stress mismatched"))]
            if replay.returncode or rows(replay) != rows(control):
                raise AssertionError(f"Pipe and file replay differ for {producer}")
        return payload

    def reject(label, data, diagnostic, *, single_bit=False):
        """Distinguish intended rejections from crashes and unrelated build failures."""
        altered.write_bytes(data)
        result = execute(altered)
        if os.name == "posix" and label in ("final high word", "truncated integer trace"):
            replay = execute("-", data)
            if not replay.returncode or diagnostic not in replay.stderr:
                raise AssertionError(f"Pipe replay accepted {label}")
        output = result.stdout.splitlines()
        if (not result.returncode or diagnostic not in result.stderr
                or "Warp stress mismatched words 0" in output):
            raise AssertionError(f"Unexpected handling of {label}\n{result.stdout}\n{result.stderr}")
        if single_bit:
            rows = [line.split(",") for line in output if line.startswith("PARALLIX_WARP_STRESS,")]
            if (len(rows) != 1 or rows[0][1:3] != ["CPU", "0"] or rows[0][6] != "1"
                    or f"Warp stress mismatched words {len(rows)}" not in output):
                raise AssertionError(f"Expected exactly one difference on CPU and no device replay for {label}")
        print(f"Rejected {label}", flush=True)

    def flip(data, offset):
        """Toggle one low bit, leaving all other bytes unchanged."""
        copy = bytearray(data)
        copy[offset] ^= 1
        return copy

    # Keep program boundaries intact. Concatenating the two rows would invent
    # transitions even though the only observed triples are 000 and 111.
    import numpy as np
    transitions = runpy.run_path(str(HERE / "program-coverage.py"))["Transitions"](2)
    transitions.observe(np.array([[0, 0, 0, 0], [1, 1, 1, 1]], dtype=np.uint8))
    if transitions.triples.tolist() != [2, 0, 0, 0, 0, 0, 0, 2] or transitions.quads.sum() != 2:
        raise AssertionError("Counted a transition across a program boundary")
    try:
        transitions.report("incomplete", 2, 4, True)
    except ValueError as error:
        if "Missing ordered triples" not in str(error):
            raise
    else:
        raise AssertionError("Accepted incomplete transition coverage")

    matrix = generate("linear-reference.py", "--stress", "257", "--distribution", "uniform")
    reject("one bit in inverse gradient", flip(matrix, -4), "column 144 Warp 0x", single_bit=True)
    reject("truncated matrix", matrix[:-1], "truncated Warp stress data")
    reject("extra bytes", matrix + b"\0", "Unexpected extra Warp stress data")
    reject("modified shape", flip(matrix, 20), "Warp stress shape mismatch")
    reject("wrong version", flip(matrix, 0), "Unexpected Warp stress header")
    reject("truncated header", matrix[:7], "truncated Warp stress data")
    reject("zero lanes", matrix[:12] + bytes(4) + matrix[16:], "Unexpected Warp stress header")
    reject("oversized domain", matrix[:12] + b"\xff" * 4 + matrix[16:], "Unexpected Warp stress header")
    rigid = generate("rigid-reference.py", "--stress", "37")
    reject("one bit in pose gradient", flip(rigid, -4), "column 203 lane 36 Warp 0x", single_bit=True)
    reject("truncated rigid block", rigid[:-1], "Invalid rigid stress block")
    reject("modified rigid dimensions", flip(rigid, 20), "Invalid rigid stress block")
    narrow = generate("float16-reference.py", "--stress", "263", "--seed", "1938415217")
    reject("signed half word", flip(narrow, 20 + 263 * 4 + 4),
           "scalar16.float16 program 0 column 1", single_bit=True)
    reject("bfloat final step", flip(narrow, -4), "scalar16.bfloat16 program 262 column 38",
           single_bit=True)
    reject("truncated half trace", narrow[:-1], "Truncated 16-bit trace")
    reject("extra half word", narrow + bytes(4), "Unexpected data after 16-bit trace")
    reject("wrong half length", flip(narrow, 16), "Invalid 16-bit program header")
    reject("excessive half programs", narrow[:12] + bytes([255]) * 4 + narrow[16:],
           "Invalid 16-bit program header")
    atomic = generate("atomic-reference.py", "--stress", "268", "--seed", "3562184091")
    reject("first returned word", flip(atomic, 20), "atomic.uint32 program 0 step 0 before", single_bit=True)
    reject("signed state", flip(atomic, 20 + 67 * 256 + 4), "atomic.int32 program 67 step 0 after",
           single_bit=True)
    reject("final floating state", flip(atomic, -4), "atomic.float32 program 267 step 31 after",
           single_bit=True)
    reject("truncated atomic trace", atomic[:-1], "Truncated atomic trace")
    reject("extra atomic data", atomic + b"0", "Unexpected data after atomic trace")
    reject("invalid atomic groups", flip(atomic, 12), "Invalid atomic program header")
    reject("wrong atomic length", flip(atomic, 16), "Invalid atomic program header")

    integer = generate("integer-reference.py", "--stress", "264", "--seed", "4219861409")
    reject("first integer bit", flip(integer, 20), "integer.int8 program 0 step 0 op", single_bit=True)
    reject("final high word", flip(integer, -20), "integer.uint64 program 263 step 31 op", single_bit=True)
    reject("integer conversion", flip(integer, -4), "integer.uint64 program 263 step 24 op", single_bit=True)
    reject("truncated integer trace", integer[:-1], "Truncated integer trace")
    reject("extra integer data", integer + b"0", "Unexpected data after integer trace")
    reject("uneven type groups", flip(integer, 12), "Invalid integer program header")
    reject("wrong integer length", flip(integer, 16), "Invalid integer program header")
    combo = generate("combo-reference.py", "--stress", "127", "--seed", "49317")
    first_trace = 20 + 127 * 65 * 4
    reject("first intermediate bit", flip(combo, first_trace), "program 0 step 0 op", single_bit=True)
    reject("final intermediate bit", flip(combo, -4), "program 126 step 15 op", single_bit=True)
    reject("truncated program", combo[:-1], "Truncated random program batch")
    reject("extra program data", combo + bytes(4), "Unexpected data after program trace")
    reject("wrong program length", flip(combo, 16), "Invalid program header")
    duplicate = bytearray(combo)
    for step in range(16):
        op = 24 + step * 16
        duplicate[op + 260:op + 264] = duplicate[op:op + 4]
    reject("repeated sequence with different operands", duplicate, "Repeated operator sequence")
    invalid = bytearray(combo)
    invalid[24:28] = bytes.fromhex("00 00 00 42")
    reject("invalid opcode", invalid, "Invalid program opcode")
    # The feedback source must be an actual complete trace.
    producer_log = scratch / "producer.log"
    control = subprocess.run(["xmake", "run", "parallix_test"], capture_output=True, text=True,
                             env=dict(env, PARALLIX_BITS="1", PARALLIX_COVERAGE="1"), check=True)
    producer_log.write_text(control.stdout, encoding="utf-8")
    feedback = generate("combo-reference.py", "--feedback", str(producer_log), "--stress", "17",
                        "--seed", "3986876783")
    reject("feedback source count", flip(feedback, 20), "Invalid feedback source count")
    reject("missing feedback sources", feedback[:32], "Truncated feedback sources")
    reject("one bit after 64 steps", flip(feedback, -4), "program 16 step 63 op", single_bit=True)
    particle = generate("particle-reference.py")
    reject("one bit in last particle derivative", flip(particle, -4), "column 5 Warp 0x", single_bit=True)
    reject("truncated particle", particle[:-2], "Truncated particle batch")
    reject("corrupt launch schedule", flip(particle, 20), "Unexpected particle launch schedule")
    reject("extra particle", particle + bytes(36), "Unexpected particle payload length")


def gradient_checks(scratch):
    """Check both precision boundaries before the new probe may run on any device."""
    driver = runpy.run_path(str(HERE / "gradient-stress.py"))
    path = scratch / "gradient.bin"
    count = 127
    with driver["wp"].ScopedDevice("cpu"):
        driver["generate"](path, count, 31737)

    def run(data):
        path.write_bytes(data)
        return subprocess.run(["xmake", "run", "parallix_gradient_stress", path, "all"],
                              capture_output=True, text=True)

    original = path.read_bytes()
    control = subprocess.run(["xmake", "run", "parallix_gradient_stress", path, "cpu"],
                             capture_output=True, text=True, check=True)
    if any(f"PARALLIX_GRADIENT_{mode},CPU,0,{kind},31737,127,508,0" not in control.stdout
           for mode in ("STRESS", "UNOPTIMIZED", "IR_STRESS", "IR_UNOPTIMIZED")
           for kind in ("float16", "bfloat16")):
        raise AssertionError("Missing gradient control results")
    programs = 16 + count * 16
    duplicate = bytearray(original)
    duplicate[programs + 4:programs + 8] = duplicate[programs:programs + 4]
    invalid = bytearray(original)
    invalid[programs:programs + 4] = bytes.fromhex("0000804b")
    cases = [("truncated gradient", original[:-1], "Truncated gradient reference"),
             ("extra gradient data", original + bytes(1), "Extra gradient reference data"),
             ("wrong gradient header", bytes(8) + original[8:], "Invalid gradient header"),
             ("repeated gradient program", duplicate, "Repeated gradient program"),
             ("invalid gradient opcode", invalid, "Invalid 24-bit program")]
    for label, data, message in cases:
        result = run(data)
        if not result.returncode or message not in result.stderr or "PARALLIX_GRADIENT_STRESS," in result.stdout:
            raise AssertionError(f"Unexpected handling of {label}")
        print(f"Rejected {label}", flush=True)
    for index, kind in enumerate(("float16", "bfloat16")):
        altered = bytearray(original)
        altered[16 + count * (9 + 4 * index) * 4 - 4] ^= 1
        result = run(altered)
        rows = [line for line in result.stdout.splitlines() if line.startswith("PARALLIX_GRADIENT_STRESS,")]
        if (not result.returncode or "column 3 Warp 0x" not in result.stderr or len(rows) != index + 1
                or rows[-1] != f"PARALLIX_GRADIENT_STRESS,CPU,0,{kind},31737,127,508,1"):
            raise AssertionError(f"Expected one gradient bit mismatch for {kind}")
        print(f"Rejected one bit in final {kind} gradient", flush=True)


def shaped_checks(scratch):
    """Require name, rank, width and bit failures to stop before a second adapter."""
    driver = runpy.run_path(str(HERE / "shaped-stress.py"))
    path = scratch / "shaped.bin"
    count = 9
    with driver["wp"].ScopedDevice("cpu"):
        driver["generate"](path, count, 31737)

    def run(data, mode="all"):
        path.write_bytes(data)
        return subprocess.run(["xmake", "run", "parallix_shaped_stress", path, mode],
                              capture_output=True, text=True)

    original = path.read_bytes()
    control = run(original, "cpu")
    summary = "PARALLIX_SHAPED_STRESS,CPU,0,31737,9,596,51345,83295,"
    if control.returncode or summary + "0" not in control.stdout:
        raise AssertionError(f"Missing shaped control {control.stdout} {control.stderr}")

    def flip(index):
        altered = bytearray(original)
        altered[index] ^= 1
        return altered

    for label, data, message in [
        ("wrong shaped count", flip(16), "Invalid shaped stress header"),
        ("wrong shaped width", flip(28), "Incorrect component count"),
        ("wrong shaped name", flip(36), "Wrong shaped program order"),
        ("truncated shaped data", original[:-1], "Truncated shaped reference"),
        ("extra shaped data", original + bytes(1), "Unexpected shaped program count"),
    ]:
        result = run(data)
        if not result.returncode or message not in result.stderr or "PARALLIX_SHAPED_STRESS," in result.stdout:
            raise AssertionError(f"Unexpected handling of {label}")
        print(f"Rejected {label}", flush=True)

    start = 20
    targets = {"floatmat.3.inverse.m", "vectorgrad.float16.6.normalize.v",
               "spatial.float32.transform_twist.tx", "doublemat.4.inverse.m",
               "vectorgrad.float64.6.normalize.v", "spatial.float64.spatial_cross_dual.xx"}
    for _ in range(596):
        size, stride, width, derivatives = struct.unpack_from("<4I", original, start)
        start += 16
        label = original[start:start + size].decode("ascii")
        start += size + 4 * count * stride
        if label in targets:
            targets.remove(label)
            for column in (width - 1, width + derivatives - 1):
                result = run(flip(start + column * 4))
                rows = [r for r in result.stdout.splitlines() if r.startswith("PARALLIX_SHAPED_STRESS,")]
                detail = f"{label} seed 31737 lane 0 column {column} Warp 0x"
                if not result.returncode or rows != [summary + "1"] or detail not in result.stderr:
                    raise AssertionError(f"Failed to localize {label} column {column}")
                print(f"Rejected one bit in {label} column {column}", flush=True)
        start += 4 * count * (width + derivatives)
    if targets or start != len(original):
        raise AssertionError("Incomplete shaped corruption checks")


def double_checks(scratch):
    """Check headers, extents and both words of matrix contraction and feedback."""
    driver = runpy.run_path(str(HERE / "float64-stress.py"))
    path = scratch / "double.bin"
    lanes = 16
    with driver["wp"].ScopedDevice("cpu"):
        driver["generate"](path, lanes, 31737)

    def run(data, mode="all"):
        path.write_bytes(data)
        return subprocess.run(["xmake", "run", "parallix_float64_stress", path, mode],
                              capture_output=True, text=True)

    original = path.read_bytes()
    control = run(original, "cpu")
    summary = "PARALLIX_DOUBLE_STRESS,CPU,0,31737,16,1184,"
    if control.returncode or summary + "0" not in control.stdout:
        raise AssertionError(f"Missing binary64 control {control.stdout} {control.stderr}")

    def flip(index):
        altered = bytearray(original)
        altered[index] ^= 1
        return altered

    for label, data, message in [
        ("binary64 version", flip(7), "Invalid binary64 reference"),
        ("binary64 width", flip(16), "Invalid binary64 reference"),
        ("truncated binary64 trace", original[:-1], "Invalid binary64 trace extent"),
        ("extra binary64 data", original + bytes(1), "Invalid binary64 trace extent"),
    ]:
        result = run(data)
        if not result.returncode or message not in result.stderr or "PARALLIX_DOUBLE_STRESS," in result.stdout:
            raise AssertionError(f"Unexpected handling of {label}")
        print(f"Rejected {label}", flush=True)

    # Row eight holds infinity times zero with a quiet NaN addend.
    contraction = 24 + 8 * (3 * lanes + 8 * 13 + 12)
    for word in range(2):
        for offset, field in [(contraction, f"lane 8 word {24 + word}"),
                              (len(original) - 8, f"program 15 step 23 word {word}")]:
            result = run(flip(offset + word * 4))
            rows = [r for r in result.stdout.splitlines() if r.startswith("PARALLIX_DOUBLE_STRESS,")]
            if not result.returncode or rows != [summary + "1"] or field not in result.stderr:
                raise AssertionError(f"Failed to localize binary64 {field}")
            print(f"Rejected one bit in binary64 {field}", flush=True)


def mesh_checks(scratch):
    """Exercise geometry header validation and exact component checks before accelerator replay."""
    driver = runpy.run_path(str(HERE / "mesh-stress.py"))
    path = scratch / "mesh.bin"
    lanes = 9
    with driver["wp"].ScopedDevice("cpu"):
        driver["generate"](path, lanes, 31737)

    def run(data, mode="all"):
        path.write_bytes(data)
        return subprocess.run(["xmake", "run", "parallix_mesh_stress", path, mode],
                              capture_output=True, text=True)

    original = path.read_bytes()
    control = run(original, "cpu")
    if control.returncode or any(
            f"PARALLIX_MESH_STRESS,CPU,0,{build},31737,9,63,0" not in control.stdout
            for build in ("host", "device")):
        raise AssertionError(f"Missing mesh control {control.stdout} {control.stderr}")

    for label, data, message in [
        ("wrong mesh header", bytes(8) + original[8:], "Invalid mesh stress header"),
        ("wrong mesh face count", original[:16] + bytes(4) + original[20:], "Invalid mesh stress header"),
        ("truncated mesh", original[:-1], "Truncated mesh reference"),
        ("extra mesh data", original + bytes(1), "Unexpected trailing mesh data"),
    ]:
        result = run(data)
        if not result.returncode or message not in result.stderr or "PARALLIX_MESH_STRESS," in result.stdout:
            raise AssertionError(f"Unexpected handling of {label}")
        print(f"Rejected {label}", flush=True)

    for field in (0, 1, 2, 3, 6):
        altered = bytearray(original)
        altered[(field - 7 * lanes) * 4] ^= 1
        result = run(altered)
        rows = [r for r in result.stdout.splitlines() if r.startswith("PARALLIX_MESH_STRESS,")]
        if (not result.returncode or rows != ["PARALLIX_MESH_STRESS,CPU,0,host,31737,9,63,1"]
                or f"Mesh seed 31737 lane 0 field {field} Warp 0x" not in result.stderr):
            raise AssertionError(f"Failed to localize mesh field {field}")
        print(f"Rejected one bit in mesh field {field}", flush=True)


def ray_checks(scratch):
    """Verify a corrupt ray record fails at the first CPU pass before any device replay."""
    path = scratch / "rays.bin"
    lanes = 49
    subprocess.run([sys.executable, "-I", HERE / "ray-reference.py", path,
                    "--lanes", str(lanes), "--seed", "817431"], check=True)
    original = path.read_bytes()

    def run(data, mode="all"):
        path.write_bytes(data)
        return subprocess.run(["xmake", "run", "parallix_ray_stress", path, mode],
                              capture_output=True, text=True)

    def records(result):
        return [r for r in result.stdout.splitlines() if r.startswith("PARALLIX_RAY_STRESS,")]

    control = run(original, "cpu")
    if control.returncode or records(control) != [
            f"PARALLIX_RAY_STRESS,CPU,0,{stage},817431,49,1911,0" for stage in ("host-result", "device-output")]:
        raise AssertionError(f"Missing ray control {control.stdout} {control.stderr}")
    for label, data, message in [
        ("ray header", bytes(8) + original[8:], "Invalid ray stress header"),
        ("ray count", original[:12] + bytes(4) + original[16:], "Invalid ray stress header"),
        ("ray corner", original[:784] + bytes.fromhex("20000000") + original[788:], "Invalid ray mesh index"),
        ("truncated ray", original[:-1], "Truncated ray reference"),
        ("extra ray data", original + bytes(1), "Unexpected trailing ray data"),
    ]:
        result = run(data)
        if not result.returncode or message not in result.stderr or records(result):
            raise AssertionError(f"Unexpected handling of {label}")
        print(f"Rejected {label}", flush=True)
    for field in range(39):
        # Rotate the failing lane, including both the first and last records.
        lane = field * (lanes - 1) // 38
        altered = bytearray(original)
        altered[4 * (39 * (lane - lanes) + field)] ^= 1
        result = run(altered)
        if (not result.returncode or records(result) != ["PARALLIX_RAY_STRESS,CPU,0,host-result,817431,49,1911,1"]
                or f"Ray seed 817431 lane {lane} field {field} Warp 0x" not in result.stderr):
            raise AssertionError(f"Failed to localize ray field {field}")
        print(f"Rejected one bit in ray field {field}", flush=True)


def fabric_checks(scratch):
    """Ensure corrupt physical locations cannot be hidden by a correct logical trace."""
    driver = runpy.run_path(str(HERE / "fabric-stress.py"))
    path = scratch / "fabric.bin"
    count = 41
    with driver["wp"].ScopedDevice("cpu"):
        driver["generate"](path, count * 4, 31737)
    original = path.read_bytes()

    def run(data, mode="all"):
        path.write_bytes(data)
        return subprocess.run(["xmake", "run", "parallix_fabric_stress", path, mode],
                              capture_output=True, text=True)

    control = run(original, "cpu")
    expected = [f"PARALLIX_FABRIC_STRESS,CPU,0,{mode},31737,41,2132,0" for mode in driver["MODES"]]
    if control.returncode or any(row not in control.stdout for row in expected):
        raise AssertionError(f"Failed Fabric control {control.stdout} {control.stderr}")

    def reject(label, data, message, complete):
        result = run(data)
        lines = [line for line in result.stdout.splitlines() if line.startswith("PARALLIX_FABRIC_STRESS,")]
        if not result.returncode or message not in result.stderr or lines != expected[:complete]:
            raise AssertionError(f"Unexpected {label} result {lines} {result.stderr}")
        print(f"Rejected {label}", flush=True)

    def replace(offset, word):
        return original[:offset] + struct.pack("<I", word) + original[offset + 4:]

    reject("wrong Fabric version", replace(0, 0), "Invalid Fabric stress header", 0)
    reject("wrong Fabric steps", replace(16, 23), "Invalid Fabric stress header", 0)
    reject("wrong Fabric layout size", replace(20, 514), "Invalid Fabric stress layout size", 0)
    reject("overflowing Fabric offset", replace(28, 2**32 - 1), "Invalid Fabric stress segment", 0)
    reject("truncated Fabric storage", original[:-1], "Truncated Fabric stress fixture", 3)
    reject("extra Fabric data", original + bytes(1), "Trailing Fabric stress bytes", 3)
    start = 20
    for mode, name in enumerate(driver["MODES"]):
        buckets = struct.unpack_from("<I", original, start)[0]
        table = start + 4 + buckets * 8
        if mode % 2:
            second = struct.unpack_from("<I", original, table + 4)[0]
            reject(f"duplicate {name} index", replace(table, second), "Invalid Fabric stress permutation", mode)
        if mode >= 2:
            first = struct.unpack_from("<I", original, start + 8)[0]
            reject(f"overlapping {name} rows", replace(start + 16, first), "Aliased Fabric stress storage", mode)
            reject(f"empty {name} row", replace(start + 4, 0), "Invalid Fabric stress segment", mode)
        trace = table + count * (16 + (8 if mode == 1 else 4 if mode == 3 else 0))
        storage = trace + count * 48 * 4
        start = storage + count * 16
        for field, byte, word in (("trace", trace, 0), ("trace", storage - 4, count * 48 - 1),
                                  ("storage", start - 4, count * 4 - 1)):
            altered = bytearray(original)
            altered[byte] ^= 1
            reject(f"one bit in {name} {field} at {word}", altered, f"{field} word {word} Warp 0x", mode)
    if start != len(original):
        raise AssertionError("Unconsumed Fabric reference bytes")


def main():
    """Build the same executable as smoke.py in a disposable xmake workspace."""
    parent = os.environ.get("NXR_TEST_RUN_DIR")
    if not parent:
        return subprocess.call([sys.executable, "-I", HERE.parent / "run-clean.py",
                                "--parallix_only=y", "--", sys.executable, "-I", Path(__file__).resolve()])
    subprocess.run(["xmake", "build", "parallix_test"], check=True)
    with TemporaryDirectory(dir=parent) as directory:
        check(Path(directory))
        subprocess.run(["xmake", "build", "parallix_gradient_stress"], check=True)
        gradient_checks(Path(directory))
        subprocess.run(["xmake", "build", "parallix_shaped_stress"], check=True)
        shaped_checks(Path(directory))
        subprocess.run(["xmake", "build", "parallix_float64_stress"], check=True)
        double_checks(Path(directory))
        subprocess.run(["xmake", "build", "parallix_mesh_stress"], check=True)
        mesh_checks(Path(directory))
        subprocess.run(["xmake", "build", "parallix_ray_stress"], check=True)
        ray_checks(Path(directory))
        subprocess.run(["xmake", "build", "parallix_fabric_stress"], check=True)
        fabric_checks(Path(directory))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
