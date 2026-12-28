"""Record Warp CPU's forward, replay and reverse print bytes and all array words."""

from pathlib import Path
import subprocess
import sys

import numpy as np
import warp as wp

wp.config.quiet = True


@wp.kernel
def first(a: wp.array[float], p: wp.array[float]):
    i = wp.tid()
    x = a[i]
    if i == 1:
        wp.print("first")
        wp.print(x)
    y = x * x
    if i == 1:
        wp.print(y)
        wp.print(wp.vec3(x, y, -x))
        wp.print(x < 0.0)
        wp.print(wp.uint32(12))
        wp.print(x)
    h = wp.float16(x)
    b = wp.bfloat16(x)
    d = wp.float64(x)
    if i == 1:
        wp.print(h)
        wp.print(b)
        wp.print(d)
        wp.print(wp.float16(-x))
    p[i] = x + y + float(h) * 0.25 + float(b) * 0.125 + float(d) * 0.5


@wp.kernel
def second(p: wp.array[float], out: wp.array[float]):
    i = wp.tid()
    v = p[i]
    if i == 1:
        wp.print("second")
        wp.print(v)
    z = v * v - v
    if i == 1:
        wp.print(z)
        wp.print(v)
    out[i] = z


def run(seed):
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"):
        x = wp.array([1.0, -2.5, 0.5], dtype=float, requires_grad=True)
        p = wp.zeros_like(x)
        out = wp.zeros_like(x)
        weights = wp.array([-0.5, seed, 3.0], dtype=float)
        with wp.Tape() as tape:
            wp.launch(first, 3, inputs=[x], outputs=[p])
            wp.launch(second, 3, inputs=[p], outputs=[out])
        tape.backward(grads={out: weights})
        wp.synchronize()
        words = [word for array in (x, p, out, x.grad)
                 for word in array.numpy().view(np.uint32)]
        print("WORDS", *words, file=sys.stderr)


def capture(seed):
    proc = subprocess.run([sys.executable, "-I", __file__, str(seed)], check=True, capture_output=True)
    data = proc.stdout.replace(b"\r\n", b"\n")
    text = data[data.index(b"first\n"):]
    words = next(line.split()[1:] for line in proc.stderr.splitlines() if line.startswith(b"WORDS "))
    if len(words) != 12 or text.count(b"first\n") != 3 or not text.endswith(b"adj: first\n"):
        raise ValueError("Unexpected Warp print replay")
    return " ".join(map(str, [seed, *map(int, words), len(text), *text])) + "\n"


if __name__ == "__main__":
    if len(sys.argv) > 1:
        run(float(sys.argv[1]))
    else:
        data = "".join(capture(seed) for seed in (2, -3, 0))
        Path(__file__).with_suffix(".txt").write_bytes(data.encode("ascii"))
