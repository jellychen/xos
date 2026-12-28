"""Check native continuity claims against pinned SolidCraft methods and SMLib tensor jets."""

import argparse
import hashlib
import math
from pathlib import Path
import subprocess
import tempfile


REVISION = "2e34587e1c246dbce92b509ae07a7022344798c8"


def rust_block(text, signature):
    """Extract a complete definition from these pinned, brace-balanced Rust methods."""
    start = text.index(signature)
    if text.count(signature) != 1:
        raise ValueError(f"ambiguous method {signature}")
    depth = 0
    for i in range(text.index("{", start), len(text)):
        depth += (text[i] == "{") - (text[i] == "}")
        if depth == 0:
            return text[start:i + 1]
    raise ValueError(f"incomplete method {signature}")


def rust_driver(repo):
    """Keep upstream method bodies intact, omitting serialization and unrelated trait methods."""
    def source(path):
        return subprocess.check_output(
            ["git", "-C", repo, "show", f"{REVISION}:crates/{path}.rs"], text=True)

    api = source("kernel-api/src/continuity")
    held = source("kernel-api/src/held")
    order = source("kernel-solidcore/src/continuity_order")
    loop = source("kernel-solidcore/src/loopback")
    if "fn version(" in loop:
        raise ValueError("check loopback version override")

    return f"""
extern crate self as solidcraft_kernel_api;

#[derive(Clone, Copy, Default, PartialEq, Eq, Ord, PartialOrd)]
{rust_block(api, 'pub enum Continuity {')}
#[derive(Clone, Copy, Debug)]
{rust_block(api, 'pub enum Construction {')}
impl Construction {{
    {rust_block(api, 'pub fn lowest(')}
}}
#[derive(Clone, Copy)]
{rust_block(api, 'pub struct ContinuityLevels {')}
impl ContinuityLevels {{
    {rust_block(api, 'pub fn new(lowest:')}
    {rust_block(api, 'pub fn default_for(')}
    {rust_block(api, 'pub fn builds(')}
}}
trait HeldKernel {{
    {rust_block(held, 'fn continuity_levels(')}
    {rust_block(held, 'fn version(')}
}}
mod continuity_order {{
    use super::*;
    {rust_block(order, 'pub fn solidcore_levels(')}
}}
struct DefaultKernel;
impl HeldKernel for DefaultKernel {{}}
struct LoopbackKernel;
impl HeldKernel for LoopbackKernel {{
    {rust_block(loop, 'fn continuity_levels(')}
}}
fn mask(levels: ContinuityLevels) -> u32 {{
    use Continuity::*;
    let mut result = 0;
    for g in [G0, G1, G2, G3, G4] {{
        if levels.builds(g) {{ result |= 1 << (g as u32); }}
    }}
    result
}}
fn main() {{
    use Construction::*;
    assert!(DefaultKernel.version().is_none() && LoopbackKernel.version().is_none());
    for by in [Patch, Bridge, Network, Match, BlendCurve, Fillet, FilletCorner, Extend, LoftEnds] {{
        println!("{{}} {{:?}} {{}} {{}}", by as usize, by,
            mask(DefaultKernel.continuity_levels(by)), mask(LoopbackKernel.continuity_levels(by)));
    }}
}}
"""


def compare_levels(original, report):
    """Check all 45 offers, retaining every missing order separately from an invalid claim."""
    local = {}
    for line in report.splitlines():
        if line.startswith("levels "):
            _, index, mask = line.split()
            local[int(index)] = int(mask)
    if set(local) != set(range(9)) or "backend turbo-shape unknown" not in report.splitlines():
        raise ValueError("unexpected native identity or incomplete report")

    print("construction default solidcore native missing")
    offered = supported = 0
    seen = set()
    for line in original.splitlines():
        index, name, default, shipped = line.split()
        index, default, shipped = int(index), int(default), int(shipped)
        current = local[index]
        if index in seen or current & ~shipped:
            raise ValueError(f"duplicate row or excess claim for {name}")
        seen.add(index)
        offered += shipped.bit_count()
        supported += current.bit_count()
        print(name, default, shipped, current, shipped & ~current)
    if seen != set(local) or (offered, supported) != (29, 8):
        raise ValueError("inspect changed continuity table")
    print(f"native {supported}/{offered} missing {offered-supported} version unknown")


def compare_jets(root, smlib):
    """Require all first-order jets in S, Sv, Su order, preserving signed zeros."""
    out = root / "smlib.bin"
    subprocess.run([smlib, root / "tensor.in", out, "1", "first"],
                   check=True, stdout=subprocess.DEVNULL)
    native = (root / "native.bin").read_bytes()
    reference = out.read_bytes()
    if len(native) != 128 * 14 * 33 * 9 * 8 or len(reference) != len(native):
        raise ValueError("incomplete jet replay")
    if native != reference:
        offset = next(i for i, (a, b) in enumerate(zip(native, reference)) if a != b)
        raise ValueError(f"jet {offset // 72} scalar {offset // 8 % 9} differs from SMLib")
    if not all(map(math.isfinite, memoryview(native).cast("d"))):
        raise ValueError("non-finite jet")
    print(f"SMLib jets {len(native)//72} binary64 {len(native)//8} SHA256",
          hashlib.sha256(native).hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("solidcraft", type=Path, help="Git repository with the pinned objects")
    parser.add_argument("native", type=Path, help="solid-capabilities executable")
    parser.add_argument("smlib", type=Path, help="solid-compare built with TS_REFERENCE_SMLIB")
    parser.add_argument("--rustc", default="rustc")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        source = root / "levels.rs"
        source.write_text(rust_driver(args.solidcraft))
        executable = root / "levels"
        subprocess.run([args.rustc, "--edition=2024", source, "-o", executable], check=True)
        original = subprocess.check_output([executable], text=True)
        report = subprocess.check_output(
            [args.native.resolve(), root / "tensor.in", root / "native.bin"], text=True)
        compare_levels(original, report)
        print(report.splitlines()[-1])
        compare_jets(root, args.smlib.resolve())


if __name__ == "__main__":
    main()
