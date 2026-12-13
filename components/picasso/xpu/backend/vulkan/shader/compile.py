"""Regenerate the Vulkan 1.0 modules with glslang without touching other backends."""

from pathlib import Path
import struct
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parent
with tempfile.TemporaryDirectory() as temp:
    for source, stage in (("solid.vert", "vert"), ("solid.frag", "frag"), ("sample.frag", "sample"),
                          ("filter.comp", "filter")):
        output = Path(temp) / "solid.spv"
        subprocess.run([sys.argv[1] if len(sys.argv) > 1 else "glslangValidator",
                        "-V", "-g0", str(root / source), "-o", str(output)], check=True)
        words = [f"0x{word:08x}" for word, in struct.iter_unpack("<I", output.read_bytes())]
        lines = [", ".join(words[i:i+8]) + "," for i in range(0, len(words), 8)]
        (root / (stage + ".inc")).write_text("\n".join(lines) + "\n", encoding="ascii")
