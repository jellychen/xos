"""Build the fixed SolidCraft record-level run-on method against its own Rust crates."""

import argparse
from pathlib import Path
import os
import subprocess

REVISION = "2e34587e1c246dbce92b509ae07a7022344798c8"


def reference(solidcraft, libraries, out):
    ref = f"{REVISION}:crates/kernel-solidcore/src/cylinder_clear.rs"
    source = subprocess.check_output(
        ["git", "-C", str(solidcraft), "--no-lazy-fetch", "cat-file", "blob", ref],
        text=True,
    )
    # Compile the native record branch. The synthetic wrapper holds the exact
    # solidcore-ops record and never needs the application's second backend.
    prelude = source[source.index("use solidcore_record::Vec3;"):source.index("impl Body {")]
    entry = source[source.index("    pub fn faces_clear_above_plane_in_box("):]
    method = entry[:entry.index("        // A body another kernel holds:")]
    method += entry[entry.index("        let record = self.kernel_record();"):entry.index("/// The pencil:")]
    helpers = source[source.index("fn vec3_finite("):source.index("#[cfg(test)]")]
    native = out.parent / "proof-record.rs"
    native.write_text(prelude + "impl Body {\n" + method + helpers)
    dependencies = libraries / "deps"
    command = ["rustc", "--edition=2024", "-L", f"dependency={dependencies}"]
    for alias, name in (("solidcore", "solidcore"), ("solidcore_ops", "solidcore_ops"),
                        ("solidcore_record", "solidcore_record"), ("solidcraft_geom", "cad_geom")):
        lib, = dependencies.glob(f"lib{name}-*.rlib")
        command.extend(["--extern", f"{alias}={lib}"])
    command.extend([str(Path(__file__).with_suffix(".rs")), "-o", str(out)])
    subprocess.run(command, env={**os.environ, "TS_PROOF_RECORD": str(native.resolve())}, check=True)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("solidcraft", type=Path)
    cli.add_argument("libraries", type=Path)
    cli.add_argument("out", type=Path)
    reference(**vars(cli.parse_args()))
