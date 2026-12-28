"""Replay fixed SolidCraft modelling assembly and compare independent canonical records."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
REVISION = "2e34587e1c246dbce92b509ae07a7022344798c8"
SOURCES = {
    "assembly": ("crates/kernel-api/src/assembly.rs", "62a564ae1d0a46f377dfa1a3bedd27364a136330"),
    "forms": ("crates/kernel-api/src/forms.rs", "2c37a51891d16523b377bfd7dc7276e61d7d295a"),
    "aphistory": ("crates/kernel-api/src/history.rs", "a70e8c3836e6742dcb2449a6e82a6484bcaaf8df"),
    "assemble": ("crates/kernel-solidcore/src/assemble.rs",
                 "fba96fe31af24543aa6e22142eaac6459a14aba6"),
    "modelling": ("crates/kernel-solidcore/src/backend/modelling.rs",
                  "d90bd8e45e7e9e1a2641cafa51102d84580462c3"),
    "record": ("crates/kernel-solidcore/src/record.rs", "a91f68d6e061a0f5bc92d3801fa9799bcddc55a3"),
    "body": ("crates/kernel-solidcore/src/body.rs", "c6319245faf8f94e81e10830d23f4cee69d02e40"),
    "part": ("solidcore/crates/cad-values/src/brep/part.rs",
             "4c74b79a5063dee9a4fd0ea9518d85948ed187af"),
    "history": ("solidcore/crates/cad-values/src/history.rs",
                "d92d5762369c9eb1c338b800b4a8dbe56e03d067"),
    "pcurve": ("solidcore/crates/solidcore-ops/src/pcurve.rs",
               "06a2baed157f5ed6272fd37f26de6e03e98fbe7c"),
}


def prepare(root, project):
    """Copy pinned source only into a scratch Rust reference build."""
    source = {}
    for name, (rel, expected) in SOURCES.items():
        path = root / rel
        if not path.is_file():
            path = root / (name + ".rs")
        raw = path.read_bytes()
        if hashlib.sha1(f"blob {len(raw)}\0".encode() + raw).hexdigest() != expected:
            raise ValueError(("unexpected source", path))
        source[name] = raw.decode().splitlines(keepends=True)

    def lines(name, first, last):
        return "".join(source[name][first - 1:last])

    project.mkdir(parents=True, exist_ok=True)
    for name in ("assembly", "assemble", "forms"):
        (project / (name + ".rs")).write_text("".join(source[name]))
    (project / "main.rs").write_bytes((HERE / "assemble-reference.rs").read_bytes())
    (project / "methods.rs").write_text(
        "impl Kernel {\n" + lines("modelling", 176, 182) + "}\n"
        + lines("body", 926, 939) + "impl Body {\n" + lines("body", 1153, 1155)
        + lines("body", 2219, 2230).replace('log::debug!("no history: {e}");', 'let _ = e;')
        + "}\n")
    (project / "record.rs").write_text(
        "pub use solidcore_record::brep;\nuse brep::{Brep, Edge};\n"
        "use crate::{Body, history::*};\nuse std::collections::BTreeSet;\n"
        + lines("aphistory", 77, 90) + lines("record", 74, 125) + lines("record", 141, 150))


def compare(args):
    """Require identical canonical observations and rejection outcomes."""
    outputs = {}
    with tempfile.TemporaryDirectory() as folder:
        for name in ("reference", "serial", "tbb", "sanitized"):
            program = getattr(args, name)
            if not program:
                continue
            data = subprocess.check_output([program, folder], timeout=180)
            outputs[name] = data.decode().splitlines()
    expected = outputs.pop("reference")
    if len(expected) != 32 * 16:
        raise ValueError("incomplete native sample")
    for name, rows in outputs.items():
        if rows != outputs["serial"]:
            raise ValueError(("configuration difference", name))
    for i, (actual, native) in enumerate(zip(outputs["serial"], expected, strict=True)):
        if actual == native:
            continue
        raise ValueError((i, actual[:350], native[:350]))
    def digest(rows):
        return hashlib.sha256("\n".join(rows).encode()).hexdigest()
    result = dict(solidcraft=REVISION, boxes=32, variants=16, rows=len(expected),
                  exact_matches=len(expected),
                  native_rejected=sum(x.endswith(" rejected") for x in expected),
                  local_rejected=sum(x.endswith(" rejected") for x in outputs["serial"]),
                  reference_sha256=digest(expected),
                  local_sha256={k: digest(v) for k, v in outputs.items()},
                  scope="one planar shell with straight segments")
    raw = json.dumps(result, indent=2) + "\n"
    if args.output:
        args.output.write_text(raw)
    print(raw, end="")


def main():
    """Build a reference from pinned sources or compare compiled drivers."""
    parser = argparse.ArgumentParser()
    modes = parser.add_subparsers(required=True)
    build = modes.add_parser("prepare")
    build.add_argument("root", type=Path)
    build.add_argument("folder", type=Path)
    build.set_defaults(run=lambda args: prepare(args.root, args.folder))
    replay = modes.add_parser("compare")
    for name in ("reference", "serial", "tbb", "sanitized", "output"):
        replay.add_argument("--" + name, type=Path, required=name in ("reference", "serial"))
    replay.set_defaults(run=compare)
    args = parser.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
