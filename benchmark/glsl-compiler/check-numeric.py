"""Evaluate the straight-line arithmetic in the three trusted numeric fixtures on the CPU."""

from pathlib import Path
import struct
import subprocess
import sys


def decode(path):
    """Decode supported instructions only after independent SPIR-V validation."""
    data = path.read_bytes()
    words = struct.unpack(f"<{len(data) // 4}I", data)
    widths = {}
    types = {}
    constants = {}
    body = []
    cursor = 5
    inside = False
    while cursor < len(words):
        size, op = divmod(words[cursor], 65536)
        if not size or cursor + size > len(words):
            raise ValueError("Malformed instruction")
        args = words[cursor + 1:cursor + size]
        cursor += size
        if op in (21, 22):
            widths[args[0]] = args[1]
        elif op == 43:
            kind, result, *payload = args
            types[result] = kind
            constants[result] = sum(word << (32 * i) for i, word in enumerate(payload))
        elif op == 54:
            if inside:
                raise ValueError("Expected one function")
            inside = True
        elif inside and op not in (248, 253, 56):
            if op != 62:
                types[args[1]] = args[0]
            body.append((op, args))
    return widths, types, constants, body


def bits(value):
    """Return the exact binary64 payload, including signed zero."""
    return struct.unpack("<Q", struct.pack("<d", value))[0]


def number(value):
    """Read a binary64 payload as a host double."""
    return struct.unpack("<d", struct.pack("<Q", value))[0]


def evaluate(program, initial):
    """Execute one straight-line SSBO kernel with scalar conversions and no control flow."""
    widths, types, constants, body = program
    memory = {0: initial}
    values = constants.copy()
    pointers = {}
    for op, args in body:
        if op == 62:
            address, source = args
            memory[pointers[address]] = values[source]
            continue
        kind, result, *inputs = args
        if op == 59:
            pointers[result] = -result
        elif op == 65:
            _, field = inputs
            pointers[result] = values[field]
        elif op == 61:
            values[result] = memory[pointers[inputs[0]]]
        elif op == 80:
            values[result] = tuple(values[i] for i in inputs)
        elif op == 129:
            left, right = inputs
            values[result] = bits(number(values[left]) + number(values[right]))
        elif op in (113, 114, 124, 128, 205):
            source = inputs[0]
            value = values[source]
            if op == 114:
                sign = 1 << (widths[types[source]] - 1)
                value = (value ^ sign) - sign
            elif op == 128:
                value += values[inputs[1]]
            elif op == 205:
                value = value.bit_count()
            values[result] = value & ((1 << widths[kind]) - 1)
        else:
            raise ValueError(f"Unexpected numeric instruction {op}")
    return {k: v for k, v in memory.items() if k >= 0}


def cases(name):
    """Cover every byte and halfword, and floating-point rounding boundaries."""
    if name == "extension":
        for i in range(256):
            low = i if i < 128 else i - 256
            initial = 0xABCD1200 | i
            yield initial, {0: initial, 1: low % (1 << 64), 2: low + 0x100000002}
    elif name == "population":
        for i in range(65536):
            initial = 0xCCCC0000 | i
            yield initial, {0: initial, 1: i.bit_count()}
    elif name == "double":
        for i in range(-2048, 2049):
            value = i * 2.0 ** -51
            result = bits(value + float.fromhex("0x1.0000000000001p0"))
            yield bits(value), {0: result, 1: (result, bits(-2.25))}
    else:
        raise ValueError(name)


def main(folder: Path, validator: str, compiler: str):
    """Compare local and reference words to an independent mathematical expectation."""
    count = 0
    for name in ("extension", "population", "double"):
        source = (folder / f"{name}.comp").read_text()
        # Vulkan 1.2 requires 32-bit OpBitCount. Make zero extension explicit in
        # the reference only, as glslang can otherwise emit a 16-bit base operand.
        if name == "population":
            source = source.replace("bitCount(uint16_t(b.bits))", "bitCount(uint(uint16_t(b.bits)))")
        output = folder / f"{name}.ref.spv"
        subprocess.run([compiler, "-V", "--stdin", "-S", "comp", "-o", output],
                       input=source, text=True, check=True)
        subprocess.run([validator, "--target-env", "vulkan1.2", output], check=True)
        local = decode(folder / f"{name}.spv")
        reference = decode(output)
        for value, expected in cases(name):
            for label, program in (("local", local), ("reference", reference)):
                actual = evaluate(program, value)
                if actual != expected:
                    raise ValueError(f"{name} {label} input {value:#x}: {actual} != {expected}")
            count += 1
    print(f"Verified {count} paired numeric inputs with a CPU evaluator.")


if __name__ == "__main__":
    main(Path(sys.argv[1]), *sys.argv[2:])
