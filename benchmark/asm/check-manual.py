"""Require a nonempty, ordered documentation row for every public opcode."""

from pathlib import Path
import re

module = Path(__file__).resolve().parents[2] / "components/asm"
public = re.findall(r"^\s+([A-Z][A-Z0-9_]+),", (module / "opcode.h").read_text(), re.M)
rows = re.findall(r"^\| `([A-Z][A-Z0-9_]+)` \| ([^|]+) \| ([^|]+) \|$",
                  (module / "instructions.md").read_text(), re.M)
if not public or public != [name for name, _, _ in rows]:
    raise SystemExit("Manual rows must match the public opcode sequence exactly")
if any(not operands.strip() or not description.strip() for _, operands, description in rows):
    raise SystemExit("Missing operand or instruction description")
print(f"{len(public)} opcodes documented in declaration order")
