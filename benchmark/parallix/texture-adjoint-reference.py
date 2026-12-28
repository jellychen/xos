"""Generate Warp CPU texture gradients with independent per-channel weights."""

import argparse
from hashlib import sha256
from pathlib import Path
import runpy
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions


def resolve(rank, channels):
    """Check that Warp selects the packed coordinate overload."""
    texture = wp.Texture2D if rank == 2 else wp.Texture3D
    dtype = wp.vec2 if channels == 2 else wp.vec4

    @wp.kernel(module="unique")
    def sample(tex: texture, points: wp.array[wp.vec4], out: wp.array[dtype]):
        i = wp.tid()
        p = points[i]
        if wp.static(rank == 2):
            out[i] = wp.texture_sample(tex, wp.vec2(p[0], p[1]), dtype=dtype, lod=p[3])
        else:
            out[i] = wp.texture_sample(tex, wp.vec3(p[0], p[1], p[2]), dtype=dtype, lod=p[3])

    selected = set()

    def trace(frame, event, resolved):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and resolved is not None:
            if resolved.key == "texture_sample":
                selected.add(builtin_functions[resolved.key].overloads.index(resolved))

    previous = sys.getprofile()
    try:
        sys.setprofile(trace)
        wp.load_module(module=sample.module, device="cpu")
    finally:
        sys.setprofile(previous)
    if selected != {1 if rank == 2 else 3}:
        raise ValueError(f"Unexpected texture overload {selected}")
    return sample, texture, dtype


def generate(stream, lanes, seed):
    """Exercise mixed-axis address modes, mip endpoints and nonuniform channel seeds."""
    print(lanes, seed, file=stream)
    rng = np.random.default_rng(seed)
    for rank, channels in layout["cases"]():
        sample, texture, dtype = resolve(rank, channels)
        shape = (8, 4, 2)[:rank]
        pixels = rng.uniform(-12, 12, shape[::-1] + (channels,)).astype(np.float32)
        address = wp.TextureAddressMode
        linear = wp.TextureFilterMode.LINEAR
        tex = texture(pixels, filter_mode=linear, mip_filter_mode=linear, normalized_coords=True,
                      address_mode=(address.WRAP, address.MIRROR, address.BORDER)[:rank],
                      num_mip_levels=0, device="cpu")
        mipmaps = np.concatenate([level.ravel() for level in tex._generate_mipmap_chain(pixels)])
        points = rng.uniform(-1.5, 2.5, (lanes, 4)).astype(np.float32)
        points[:, 2] = rng.uniform(-0.2, 1.2, lanes)
        points[:, 3] = rng.uniform(-0.75, 3.5, lanes)
        points[:8] = [[0, 0, 0, -1], [1, 1, 1, 0], [-0.25, 0.125, 0.5, 0.125],
                      [0.5, 0.25, 0.25, 1], [0.25, -0.25, 0.5, 1.5], [1.5, -0.75, -0.25, 2],
                      [0.5, 0.5, 0.5, 3], [0.625, 2, 0.25, 9]]
        weights = rng.uniform(-2, 2, (lanes, channels)).astype(np.float32)
        weights[:channels] = np.eye(channels)
        weights[8] = -0.0
        inputs = wp.array(points, dtype=wp.vec4, requires_grad=True)
        result = wp.empty(lanes, dtype=dtype, requires_grad=True)
        with wp.Tape() as tape:
            wp.launch(sample, lanes, inputs=[tex, inputs], outputs=[result])
        tape.backward(grads={result: wp.array(weights, dtype=dtype)})
        gradient = inputs.grad.numpy()
        if not np.all(gradient[:, [*range(rank), 3]].any(axis=0)):
            raise ValueError("Missing coordinate or LOD derivatives")
        print(rank, channels, mipmaps.size, file=stream)
        print(*mipmaps.view(np.uint32), file=stream)
        words = np.column_stack((points, weights, result.numpy(), gradient)).view(np.uint32)
        np.savetxt(stream, words, fmt="%u")
        print("Confirmed", rank, channels, mipmaps.size, lanes)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    parser.add_argument("--stress", action="store_true")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        raise RuntimeError("Expected little-endian Warp 1.20.1")
    if args.stress and args.output.resolve() == Path(__file__).with_suffix(".txt").resolve():
        parser.error("Use a separate --output for stress inputs")
    layout = runpy.run_path(str(Path(__file__).with_name("texture-adjoint-layout.py")))
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii", newline="") as stream:
        generate(stream, 4097 if args.stress else 67, 2246176555 if args.stress else 1125876953)
    if sha256(args.output.read_bytes()).hexdigest() != layout["STRESS" if args.stress else "FIXED"]:
        raise ValueError("Unexpected texture data, samples or gradients")
