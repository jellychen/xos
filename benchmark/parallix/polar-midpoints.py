"""Check the two-factor model for tiny polar angles and emit independent Warp CPU words."""

import argparse
from fractions import Fraction
import hashlib
from pathlib import Path
import sys

import numpy as np
import warp as wp


@wp.kernel
def polar(y: wp.array[wp.float32], out: wp.array[wp.float32]):
    i = wp.tid()
    out[i] = wp.atan2(y[i], 2.0)


def constants():
    """Derive the integer rounding test used by core/ir/angles.cc."""
    # The two scale factors of the reduced polynomial at zero were
    # calibrated on Apple M4. Its constant term is close to, but below, one.
    a = Fraction(float.fromhex("0x1.263513b0ff374p+0"))
    b = Fraction(float.fromhex("0x1.bd824aac4697cp-1"))
    significand = int(a * 2**52)
    delta = (1 - a * b) * 2**52
    limit = 2**22 / b
    print("First product threshold", int(2**24 / a))
    print("Low 25 multiplier bits", hex(significand % 2**25))
    print("Second product threshold", round(limit), float(round(limit) - limit),
          float(Fraction(1, 2) - delta / b))
    return float(a), float(b)


def generate(path):
    """Check every positive subnormal midpoint, including the transition to a normal result."""
    a, b = constants()
    digest = hashlib.sha256()
    upward = 0
    size = 2**18
    with wp.ScopedDevice("cpu"), path.open("xb") as stream:
        for start in range(0, 2**23, size):
            # For encodings up to 0x00ffffff the spacing is exactly 2^-149.
            lower = np.arange(start, start + size, dtype="<u4")
            odd = 2 * lower + 1
            inputs = wp.array(odd.view("<f4"))
            result = wp.empty(size, dtype=wp.float32)
            wp.launch(polar, size, inputs=[inputs], outputs=[result])
            words = result.numpy().view("<u4")
            # Model the two intermediate rounding operations independently.
            # Only actual Warp words enter the output file.
            model = np.rint(((odd.astype("f8") * a) * b) * 0.5).astype("<u4")
            if not np.array_equal(words, model):
                raise ValueError(f"Changed atan2 midpoint rounding in block {start}")
            upward += np.count_nonzero(words == lower + 1)
            digest.update(words)
            stream.write(words)
    if digest.hexdigest() != "cd8704c6b980665f4c3c9051d6d0c0d344680f916c7f6bd94bbc336a1cd999b2":
        raise ValueError("Unexpected Warp midpoint digest")
    print(f"PARALLIX_POLAR_REFERENCE,{2**23},{upward},{digest.hexdigest()}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        sys.exit("Requires little-endian Warp 1.20.1")
    generate(args.path)
