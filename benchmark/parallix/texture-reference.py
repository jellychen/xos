"""Regenerate immutable image words, samples and coordinate gradients with Warp CPU."""

from pathlib import Path

import numpy as np
import warp as wp

LINEAR = wp.TextureFilterMode.LINEAR
CLOSEST = wp.TextureFilterMode.CLOSEST
CLAMP = wp.TextureAddressMode.CLAMP
WRAP = wp.TextureAddressMode.WRAP
MIRROR = wp.TextureAddressMode.MIRROR
BORDER = wp.TextureAddressMode.BORDER


@wp.kernel
def line(tex: wp.Texture1D, points: wp.array[wp.vec4], result: wp.array[float]):
    i = wp.tid()
    result[i] = wp.texture_sample(tex, points[i][0], dtype=float)


@wp.kernel
def line_lod(tex: wp.Texture1D, points: wp.array[wp.vec4], result: wp.array[float]):
    i = wp.tid()
    p = points[i]
    result[i] = wp.texture_sample(tex, p[0], dtype=float, lod=p[3])


@wp.kernel
def plane(tex: wp.Texture2D, points: wp.array[wp.vec4], result: wp.array[float]):
    i = wp.tid()
    p = points[i]
    result[i] = wp.texture_sample(tex, p[0], p[1], dtype=float)


@wp.kernel
def plane_pair(tex: wp.Texture2D, points: wp.array[wp.vec4], result: wp.array[wp.vec2]):
    i = wp.tid()
    p = points[i]
    result[i] = wp.texture_sample(tex, wp.vec2(p[0], p[1]), dtype=wp.vec2, lod=p[3])


@wp.kernel
def plane_rgba(tex: wp.Texture2D, points: wp.array[wp.vec4], result: wp.array[wp.vec4]):
    i = wp.tid()
    p = points[i]
    result[i] = wp.texture_sample(tex, p[0], p[1], dtype=wp.vec4, lod=p[3])


@wp.kernel
def volume_lod(tex: wp.Texture3D, points: wp.array[wp.vec4], result: wp.array[float]):
    i = wp.tid()
    p = points[i]
    result[i] = wp.texture_sample(tex, p[0], p[1], p[2], dtype=float, lod=p[3])


@wp.kernel
def volume_pair(tex: wp.Texture3D, points: wp.array[wp.vec4], result: wp.array[wp.vec2]):
    i = wp.tid()
    p = points[i]
    result[i] = wp.texture_sample(tex, wp.vec3(p[0], p[1], p[2]), dtype=wp.vec2)


@wp.kernel
def volume_rgba(tex: wp.Texture3D, points: wp.array[wp.vec4], result: wp.array[wp.vec4]):
    i = wp.tid()
    p = points[i]
    result[i] = wp.texture_sample(tex, wp.vec3(p[0], p[1], p[2]), dtype=wp.vec4, lod=p[3])


# Dimensions here follow the sampler's u, v, w order. NumPy uses the reverse.
CASES = [
    (line, (7,), 1, np.float32, 1, LINEAR, LINEAR, CLAMP, False),
    (plane_pair, (5, 3), 2, np.uint8, 0, LINEAR, LINEAR, (WRAP, MIRROR), True),
    (volume_lod, (4, 2, 3), 1, np.float32, 0, LINEAR, LINEAR, (CLAMP, BORDER, WRAP), True),
    (plane_rgba, (3, 3), 4, np.float16, 0, CLOSEST, CLOSEST, (BORDER, MIRROR), True),
    (line_lod, (9,), 1, np.int8, 0, CLOSEST, LINEAR, WRAP, True),
    (plane, (6, 5), 1, np.int16, 1, LINEAR, LINEAR, (BORDER, CLAMP), False),
    (volume_pair, (4, 2, 2), 2, np.uint16, 1, LINEAR, LINEAR, (MIRROR, WRAP, BORDER), True),
    (line_lod, (7,), 1, np.int32, 0, CLOSEST, CLOSEST, MIRROR, True),
    (volume_rgba, (5, 3, 2), 4, np.uint32, 0, CLOSEST, CLOSEST, (WRAP, BORDER, CLAMP), True),
    (plane, (8, 4), 1, np.float32, 1, LINEAR, LINEAR, MIRROR, True),
    (line_lod, (8,), 1, np.float32, 0, LINEAR, LINEAR, BORDER, True),
    (line_lod, (10,), 1, np.float32, 0, CLOSEST, CLOSEST, MIRROR, True),
]


def data_for(shape, channels, dtype):
    count = int(np.prod(shape)) * channels
    data = np.arange(count, dtype=np.int64)
    if np.issubdtype(dtype, np.integer):
        info = np.iinfo(dtype)
        data = (data * 73471 + 421) % (int(info.max) - int(info.min) + 1) + int(info.min)
        data[:4] = [info.min, info.max, 0, 1]
    else:
        data = ((data * 29 + 7) % 43 - 21) * 0.125
        if dtype == np.float16:
            data[:4] = [-0.0, 2**-24, 2**-14, -2**-19]
    return np.asarray(data, dtype=dtype).reshape(shape[::-1] + (channels,))


def generate():
    assert wp.__version__ == "1.20.1"
    # Include edge centers, half-level ties, exact integer levels, and footprints
    # far outside the texture on either side of a wrap or mirror boundary.
    uvw = np.array([-3.5, -2, -1.5, -1, -0.5, -0.25, -0.125, -0.0625, 0, 0.0625,
                    0.125, 0.25, 0.375, 0.5, 0.625, 0.75, 0.875, 0.9375, 1, 1.0625,
                    1.125, 1.25, 1.5, 1.75, 2, 2.25, 3, 3.5, 4.25, 5, 6.5, 8], np.float32)
    lod = np.array([-1, 0, 0.25, 0.5, 0.75, 1, 1.25, 1.5, 1.75, 2, 2.5, 3, 8], np.float32)
    i = np.arange(67)
    points = np.stack((uvw[i % len(uvw)], uvw[(i * 7 + 3) % len(uvw)],
                       uvw[(i * 11 + 5) % len(uvw)], lod[(i * 5 + 1) % len(lod)]), axis=1)
    points[:5, :3] = [[0.25, 0.375, 0.5], [0.5, 0.5, 0.5], [0, 0, 0],
                      [1, 1, 1], [0.5625, 0.75, 0.5]]
    points[:5, 3] = [0, 1, 0.25, -1, 0.5]
    # Products rounded to integers in f32 can be just below a cell boundary.
    points[5:10] = [[x, 0.5, 0.5, 0] for x in (-1/3, -1/7, -4/5, 0.7, 0.9)]
    lines = [" ".join(map(str, points.ravel().tolist()))]
    for kernel, shape, channels, dtype, levels, spatial, mip, address, normalized in CASES:
        pixels = data_for(shape, channels, dtype)
        constructor = (wp.Texture1D, wp.Texture2D, wp.Texture3D)[len(shape) - 1]
        tex = constructor(pixels, filter_mode=spatial, mip_filter_mode=mip,
                          address_mode=address, normalized_coords=normalized,
                          num_mip_levels=levels, device="cpu")
        chain = tex._generate_mipmap_chain(pixels)
        raw = b"".join(level.tobytes() for level in chain)
        words = np.frombuffer(raw + bytes(-len(raw) % 4), dtype="<u4")
        lines.append(" ".join(map(str, words.tolist())))
        positions = wp.array(points, dtype=wp.vec4, requires_grad=True, device="cpu")
        result = wp.empty(len(points), dtype={1: float, 2: wp.vec2, 4: wp.vec4}[channels],
                          requires_grad=True, device="cpu")
        with wp.Tape() as tape:
            wp.launch(kernel, len(points), inputs=[tex, positions], outputs=[result], device="cpu")
        columns = list(result.numpy().reshape(len(points), channels).T)
        if channels == 1:
            tape.backward(grads={result: wp.ones_like(result)})
            columns.extend(positions.grad.numpy().T)
        assert np.isfinite(columns).all()
        lines.extend(" ".join(format(float(x), ".9g") for x in column) for column in columns)
    Path(__file__).with_suffix(".txt").write_text("\n".join(lines) + "\n")


if __name__ == "__main__":
    generate()
