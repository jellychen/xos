"""Exercise the production Vulkan generators without writing to the checkout."""

import argparse
import os
from pathlib import Path
import shlex
import shutil
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory


def interface_status(worker, local, reference):
    """Return the worker status for two independent binary modules."""
    data = struct.pack("=I", len(local)) + local + struct.pack("=I", len(reference)) + reference
    return subprocess.run([worker, "--compare-interfaces"], input=data, stderr=subprocess.PIPE)


def check_detection(folder, compiler, worker):
    """Require the comparator to detect valid modules with deliberately altered interfaces."""
    source = folder / "control.comp"
    binary = folder / "control.spv"
    shader = """#version 450
layout(local_size_x=1) in;
layout(constant_id=3) const uint shift=1u;
layout(std430,binding=0) buffer Data { layout(offset=0) uint value; } data;
void main(){ data.value+=shift; }
"""

    def compile_module(text):
        source.write_text(text)
        subprocess.run([compiler, "-V", "-o", binary, source], check=True)
        return binary.read_bytes()

    baseline = compile_module(shader)
    if interface_status(worker, baseline, baseline).returncode:
        raise SystemExit("The interface control failed its self-comparison")
    for before, after in (("binding=0", "binding=1"), ("offset=0", "offset=16"),
                          ("constant_id=3", "constant_id=4"), ("shift=1u", "shift=2u"),
                          ("local_size_x=1", "local_size_x=2")):
        changed = compile_module(shader.replace(before, after))
        if interface_status(worker, baseline, changed).returncode != 1:
            raise SystemExit(f"Expected a validated interface difference for {after}")
    print("Detected all five injected interface differences.", flush=True)


def compare(args):
    """Run as a compiler wrapper so both compilers receive identical temporary sources."""
    binary = Path(args[args.index("-o") + 1])
    subprocess.run([os.environ["LOCAL_COMPILER"], *args], check=True)
    local = binary.read_bytes()
    reference = binary.with_suffix(".reference.spv")
    # The test build of glslang has no SPIRV-Tools optimizer.
    options = args.copy()
    options[args.index("-o") + 1] = str(reference)
    if "-Os" in options:
        options.remove("-Os")
    subprocess.run(["glslangValidator", *options], check=True, stdout=subprocess.DEVNULL)
    target = args[args.index("--target-env") + 1] if "--target-env" in args else "vulkan1.0"
    if "spirv1.4" in args:
        target = "vulkan1.1spv1.4"
    for path in (binary, reference):
        subprocess.run(["spirv-val", "--target-env", target, path], check=True)
    other = reference.read_bytes()
    result = interface_status(os.environ["CORPUS_WORKER"], local, other)
    name = next(Path(arg).name for arg in args if arg.endswith((".vert", ".frag", ".comp")))
    if result.returncode:
        detail = result.stderr.decode(errors="replace").strip()
        raise SystemExit(f"Interface check failed for {name}, status {result.returncode} {detail}")
    print(f"Checked {name} ({target})")


def run(folder, compiler, worker):
    """Use isolated copies since each generator writes headers next to its inputs."""
    check_detection(folder, compiler, worker)
    root = Path(__file__).resolve().parents[2] / "components"
    picasso = folder / "picasso"
    adapter = folder / "adapter/backend/vulkan/shader"
    tracer = folder / "tracer"
    for src, dst in (("picasso/xpu", picasso), ("nerion/adapter", adapter),
                     ("nerion/tracer", tracer)):
        shutil.copytree(root / src / "backend/vulkan/shader", dst)
    for header in ("scene-lighting.h", "shadow-uniforms.h"):
        shutil.copy(root / "nerion/adapter" / header, folder / "adapter")

    wrapper = folder / "compare"
    command = shlex.join([sys.executable, str(Path(__file__).resolve()), "--compare"])
    wrapper.write_text(f'#!/bin/sh\nexec {command} "$@"\n')
    wrapper.chmod(0o700)
    env = dict(os.environ, LOCAL_COMPILER=str(compiler.resolve()), CORPUS_WORKER=str(worker.resolve()))
    scripts = [
        (picasso / "compile.py", wrapper),
        (adapter / "generate-capture-prefilter.py", "--compiler", wrapper),
        (adapter / "generate-lit-spirv.py", "--compiler", wrapper, "--jobs", "4"),
        (tracer / "generate-vulkan-shaders.py", "--glslang", wrapper),
    ]
    for script, *args in scripts:
        result = subprocess.run([sys.executable, script, *args], env=env, check=True,
                                stdout=subprocess.PIPE, text=True)
        count = sum(line.startswith("Checked ") for line in result.stdout.splitlines())
        if not count:
            raise SystemExit(f"No modules checked for {script.name}")
        print(f"{script.name} passed for {count} modules.", flush=True)


if __name__ == "__main__":
    if sys.argv[1:2] == ["--compare"]:
        compare(sys.argv[2:])
    else:
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("compiler", type=Path)
        parser.add_argument("worker", type=Path)
        options = parser.parse_args()
        with TemporaryDirectory() as scratch:
            run(Path(scratch), options.compiler, options.worker)
