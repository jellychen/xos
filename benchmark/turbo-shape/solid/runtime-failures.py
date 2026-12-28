"""Compare guarded sessions and retained failure identities with the pinned Rust backend."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
REVISION = "2e34587e1c246dbce92b509ae07a7022344798c8"
SOURCES = {
    "crates/kernel-solidcore/src/backend/runtime.rs": "da3bc508358f7d58bf9d5ffc434e619663877597",
    "crates/kernel-solidcore/src/failure.rs": "dc3fddaf341e0b040b21e7260ef226e1904c2aab",
    "crates/kernel-solidcore/src/lib.rs": "83f402fcdc8da67fa6c1f7e5679093331bdfcd1e",
    "crates/kernel-api/src/runtime.rs": "f6d5f27d3a9930c7a023c52d3c8c0e4595d6157b",
    "crates/kernel-api/src/error.rs": "13afc2af857a2c542144ab9faf4865486c5ddc1a",
    "crates/smlib/src/failure.rs": "9c8d528efe10ad1ae7fab1e518401f8a3a4b9a45",
    "solidcore/crates/solidcore-ops/src/session.rs": "41aaab7141f3b649356d91473481f228349d6aab",
}


def original(root, path):
    """Check the Git blob even for a detached, sparse source export."""
    data = (root / path).read_bytes()
    if hashlib.sha1(f"blob {len(data)}\0".encode() + data).hexdigest() != SOURCES[path]:
        raise ValueError(("unexpected reference revision", path))
    return data.decode()


def rust_driver(root):
    """Keep the original operations session, error lookup functions and guard bodies."""
    original(root, "solidcore/crates/solidcore-ops/src/session.rs")
    runtime = original(root, "crates/kernel-solidcore/src/backend/runtime.rs")
    api = original(root, "crates/kernel-api/src/runtime.rs")
    errors = original(root, "crates/kernel-api/src/error.rs").splitlines()
    kernel = original(root, "crates/kernel-solidcore/src/lib.rs")
    wrapper = original(root, "crates/smlib/src/failure.rs")
    adapter = original(root, "crates/kernel-solidcore/src/failure.rs")

    # Only these display variants occur in the fixture. Keep their original thiserror attributes.
    variants = []
    for name in ("Invalid", "Failed", "Internal"):
        pos = errors.index(f"    {name}(String),")
        variants.extend(errors[pos - 1:pos + 1])
    display = "#[derive(Clone, Debug, PartialEq, thiserror::Error)]\nenum KernelError {\n"
    display += "\n".join(variants) + "\n}\n"

    # The test driver supplies the native adapter's already formatted error as a String.
    code = api[api.index("#[derive(Clone, Debug, PartialEq, Eq, Hash"):api.index("#[cfg(test)]")]
    adapter = adapter[adapter.index("use std::cell"):adapter.index("/// `error` with `words`")]
    adapter = adapter.replace("pub use solidcraft_kernel_api::ErrorCode;", "use crate::ErrorCode;")
    guard = kernel[kernel.index("pub fn guard<T>"):].split("\n}")[0] + "\n}"
    guard = "\n".join(line for line in guard.splitlines() if "log::warn!" not in line)
    tls = kernel[kernel.index("thread_local! {\n    static GUARDED"):].split("\n}")[0] + "\n}"

    # Isolate only the Runtime methods under test from the much larger Backend trait.
    first = runtime[runtime.index("    fn guarded<T>"):runtime.index("    fn new_token")]
    last = runtime[runtime.index("    fn take_failure_code"):runtime.index("\n}\n\n#[cfg(test)]")]
    body = (first + last).replace("    fn ", "    pub(crate) fn ")
    methods = "impl Solidcore {\n" + body + "\n}"
    modules = [
        "mod solidcraft_smlib { #[path = " + json.dumps(str(root / "crates/smlib/src/failure.rs"))
        + "] pub mod failure; }",
        "mod failure { use crate::solidcraft_smlib;\n" + adapter + "\n}",
        "mod backend { use crate::{Solidcore, Rigor, ErrorCode}; "
        "use solidcore_ops::{session,FailureCode};\n" + methods + "\n}",
    ]
    if "pub fn code_in" not in wrapper:
        raise ValueError("unexpected native failure adapter")
    return "\n".join([display, code, tls, guard, *modules,
                      (HERE / "runtime-failure-reference.rs").read_text()])


def build_reference(root, library, output, scratch):
    """Link the unmodified solidcore-ops library from the same pinned checkout."""
    source = scratch / "probe.rs"
    source.write_text(rust_driver(root.resolve()))
    deps = library.parent / "deps"
    args = ["rustc", "--edition=2024", "-Awarnings", "-L", f"dependency={deps}",
            "--extern", f"solidcore_ops={library}"]
    for name in ("serde", "thiserror"):
        binaries = list(deps.glob(f"lib{name}-*.rlib"))
        if len(binaries) != 1:
            raise ValueError(("expected one dependency in a clean target", name))
        args.extend(["--extern", f"{name}={binaries[0]}"])
    subprocess.run([*args, source, "-o", output], check=True)


def replay(program, steps):
    """Check all rows and preserve the precise sequence of pending and retained records."""
    result = subprocess.run([program, str(steps)], stdout=subprocess.PIPE, check=True, timeout=180)
    if result.stdout.count(b"\n") != steps:
        raise ValueError(("incomplete replay", program))
    return result.stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("serial", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--source", type=Path, help="Pinned SolidCraft source tree")
    parser.add_argument("--library", type=Path, help="Original libsolidcore_ops.rlib")
    parser.add_argument("--reference", type=Path, help="Replay an existing reference driver")
    parser.add_argument("--save-reference", type=Path, help="Keep the freshly built driver")
    parser.add_argument("--tbb", type=Path)
    parser.add_argument("--sanitized", type=Path)
    parser.add_argument("--steps", type=int, default=100000)
    args = parser.parse_args()
    if not 1 <= args.steps <= 1000000:
        parser.error("invalid replay length")
    if args.reference:
        if args.source or args.library or args.save_reference:
            parser.error("use either an existing reference or a new build")
        expected = replay(args.reference, args.steps)
    else:
        if not args.source or not args.library:
            parser.error("a new build requires --source and --library")
        with tempfile.TemporaryDirectory() as directory:
            program = args.save_reference or Path(directory) / "reference"
            build_reference(args.source, args.library, program, Path(directory))
            expected = replay(program, args.steps)
    actions = Counter(int(row.split(b" ", 2)[1]) for row in expected.splitlines())
    report = dict(reference=REVISION, steps=args.steps, seed=274061, actions=dict(actions),
                  reference_sha256=hashlib.sha256(expected).hexdigest())
    for name in ("serial", "tbb", "sanitized"):
        program = getattr(args, name)
        if not program:
            continue
        actual = replay(program, args.steps)
        if actual != expected:
            for i, (a, b) in enumerate(zip(expected.splitlines(), actual.splitlines(), strict=True)):
                if a != b:
                    raise ValueError((name, i, a, b))
            raise ValueError(("output length", name))
        report[name] = hashlib.sha256(actual).hexdigest()
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")


if __name__ == "__main__":
    main()
