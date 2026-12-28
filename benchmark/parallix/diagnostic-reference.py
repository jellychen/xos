"""Capture the Warp CPU transcript including trailing spaces and line endings."""

from pathlib import Path
import subprocess
import sys

import warp as wp

wp.config.quiet = True


@wp.kernel
def messages(x: wp.array[float]):
    i = wp.tid()
    if i < 0:
        wp.breakpoint()
    if i == 1:
        v = x[i]
        wp.print("begin")
        wp.print(v)
        wp.print(wp.uint32(42))
        wp.print(v < 0.0)
        wp.print(wp.vec3(v, 0.0, 4.5))
        wp.printf("lane %u %+.2f 0x%04x %%\n", wp.uint32(i), v, wp.uint32(255))
        for j in range(2):
            wp.printf("step %d\n", j)
        wp.expect_near(v, v)
        wp.expect_near(v, v + 0.5, 0.5)
        wp.expect_near(v, 0.0)
        wp.expect_near(wp.vec3(v, 1.0, 3.0), wp.vec3(v, 1.0, 4.0), 0.25)
        wp.print("end")


def run():
    assert wp.__version__ == "1.20.1"
    values = wp.array([100.0, -1.25, 200.0], dtype=float, device="cpu")
    wp.launch(messages, len(values), inputs=[values], device="cpu")
    wp.synchronize()


if __name__ == "__main__":
    if "--child" in sys.argv:
        run()
    else:
        output = subprocess.check_output([sys.executable, "-I", __file__, "--child"])
        text = output.decode().replace("\r\n", "\n")
        # Drop the runtime banner and compilation timing before the kernel.
        assert text.count("begin\n") == 1
        text = text[text.index("begin\n"):]
        assert text.startswith("begin\n") and text.endswith("end\n"), repr(text)
        Path(__file__).with_suffix(".txt").write_bytes(text.encode())
