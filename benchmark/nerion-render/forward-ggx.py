"""Generate filtered reflection and transmission coefficients for the forward path.

Only NumPy is required. The reference integrals are described in Blender 5.1.2
eevee_lut_comp.glsl. Reflection uses bounded visible normals and a Hammersley
sequence. Transmission uses quadrature over visible slopes. The generator
runs offline with no runtime dependency on a reference renderer.
"""

import argparse
from pathlib import Path

import numpy as np
from numpy.polynomial.legendre import leggauss


def reflect_grid(width):
    """Integrate visible GGX normals using spherical caps and a 2D Hammersley sequence."""
    # The offline EEVEE reference uses 512² sequential float32 additions per
    # texel. A pairwise reduction would alter the split sum near smooth lobes.
    # See eevee_lut_comp.glsl and Tokuyoshi & Eto, Bounded VNDF Sampling
    # for Smith-GGX Reflections. The implementation here integrates a NumPy
    # array of cap heights for each stretched view.
    count = 512**2
    k = np.arange(count, dtype=np.uint32)
    rev = np.zeros_like(k)
    for bit in range(count.bit_length() - 1):
        rev = (rev << 1) | ((k >> bit) & 1)
    u = k.astype("f4") / np.float32(count)
    phi = rev.astype("f4") * np.float32(2*np.pi/count)
    cosine = np.cos(phi)
    sine = np.sin(phi)
    # Cover the reference lattice before packing into portable uniform storage.
    table = np.empty((width, width, 3))
    for y in range(width):
        vz = np.float32(np.clip(1 - (y/(width-1))**2, 1e-4, 0.9999))
        vx = np.sqrt(1 - vz*vz)
        for x in range(width):
            a = np.float32(max(x/(width-1), 1e-6)**2)
            slope = a * vx
            norm = np.sqrt(slope*slope + vz*vz)
            # Bound the visible cap in the stretched view frame.
            cap = (1 - a*a) / (1 + a*a * ((1-vx)/(1+vx)))
            z = u - (1-u)*(cap*vz/norm)
            radius = np.sqrt(np.maximum(1 - z*z, 0))
            hx = a * (radius*cosine + slope/norm)
            hy = a * radius*sine
            hz = z + vz/norm
            # At zero width the antipodal endpoint has no half vector.
            inv = 1 / np.sqrt(np.maximum(hx*hx + hy*hy + hz*hz, 1e-30))
            vh = np.clip((vx*hx + vz*hz)*inv, 0, 1)
            nl = np.maximum(2*vh*hz*inv - vz, 0)
            mask = 2 * nl / (nl + np.sqrt(nl*nl + a*a*(1 - nl*nl)))
            # Correct Smith masking for the bounded cap's reduced solid angle.
            mask *= (norm + cap*vz) / (norm + vz)
            edge = (1 - vh)**5
            for channel, basis in enumerate((1 - edge, edge, edge*vh*(1-vh))):
                table[y, x, channel] = np.cumsum(mask*basis, dtype="f4")[-1]/np.float32(count)
    return table


def reflection(high):
    """Resample the 64² reference lattice into a 32² grid for the 16 KiB block."""
    # Solve for the coefficients after bilinear reconstruction. The two
    # axes use the same hat functions. Factoring the separable fit keeps
    # the solve small and preserves detail close to the grazing horizon.
    positions = np.linspace(0, 31, 64)
    kernel = np.maximum(0, 1 - np.abs(positions[:, None] - np.arange(32)))
    projection = np.linalg.solve(kernel.T @ kernel, kernel.T)
    fitted = np.einsum("ia,jb,abc->ijc", projection, projection, high)
    if not np.isfinite(high).all() or high.min() < 0 or high.max() > 1.001:
        raise ValueError("Invalid reflection integral")
    return np.clip(fitted, 0, 1)


def refraction(width, order, amplitude):
    """Integrate the transmitted Schlick basis over visible slopes."""
    u, weight = leggauss(order)
    u, weight = 0.5 * (u + 1), 0.5 * weight
    roughness = np.linspace(0, 1, width)
    mu = np.clip(1 - np.linspace(0, 1, width)**2, 1e-4, 0.9999)
    alpha = np.maximum(roughness, 1e-6)[None, :, None, None]**2
    mu = mu[:, None, None, None]
    # Symmetric positive and negative slope directions on either side of pi/2.
    azimuth = np.concatenate((u, u + 1)) * (0.5 * np.pi)
    x = np.sqrt(1 - mu**2) * np.cos(azimuth)[:, None]
    weights = 0.5 * np.tile(weight, 2)[:, None] * weight
    norm = mu + np.sqrt(mu**2 + alpha**2 * (1 - mu**2))

    # The outer limit of visible slopes bounds the radial integral.
    limit = np.minimum(np.pi / 2, np.arctan2(mu, -alpha * x))
    radius = limit * u
    s, c = np.sin(radius), np.cos(radius)
    projected = np.maximum(mu * c + x * alpha * s, 0)
    density = weights * limit * 4 * s * projected / norm
    length = np.hypot(c, alpha * s)
    vh, nh = np.clip(projected / length, 0, 1), c / length

    eta = (1 + amplitude) / (1 - amplitude)
    nl = (mu + (np.sqrt(eta**2 - 1 + vh**2) - vh) * nh) / eta

    # The view-side Smith term is already part of the visible-slope density.
    nl = np.clip(nl, 0, 1)
    visibility = 2 * nl / (nl + np.sqrt(nl**2 + alpha**2 * (1 - nl**2)))
    kernel = density * visibility
    edge = (1 - vh)**5
    return np.sum(kernel * (1 - edge), axis=(-1, -2))


def full_grid(high):
    """Store full-resolution RGB16F coefficients for the layered material table."""
    words = high.astype("<f2").view("<u2").ravel()
    lines = ["// Generated by benchmark/nerion-render/forward-ggx.py --layered."]
    for i in range(0, words.size, 12):
        lines.append("    " + ", ".join(f"0x{x:04x}" for x in words[i:i+12]) + ",")
    return "\n".join(lines) + "\n"


def generate(order, layered=None):
    """Pack pairs of binary16 values into little-endian shader words."""
    high = reflect_grid(64)
    coefficients = reflection(high)
    split, tint = coefficients[..., :2], coefficients[..., 2]
    # The volume varies fastest with the square root of Fresnel amplitude.
    amplitude = np.clip(np.linspace(0, 1, 16)**2, 1e-4, 0.9999)
    transmission = np.stack([refraction(16, order, a) for a in amplitude]).transpose(2, 1, 0)
    grids = np.concatenate([g.ravel() for g in (split, tint, transmission)])
    if grids.size != 7168 or not np.isfinite(grids).all() or grids.min() < 0 or grids.max() > 1.001:
        raise ValueError("Invalid optical coefficient grid")
    words = np.clip(grids, 0, 1).astype("<f2").view("<u4")
    lines = ["// Generated by benchmark/nerion-render/forward-ggx.py."]
    for i in range(0, words.size, 8):
        lines.append("    " + ", ".join(f"0x{x:08x}" for x in words[i:i+8]) + ",")
    if layered is not None:
        layered.write_text(full_grid(high), encoding="utf-8")
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--layered", type=Path, help="Output path for closure-ggx.inc")
    parser.add_argument("--order", default=32, type=int)
    args = parser.parse_args()
    args.output.write_text(generate(args.order, args.layered), encoding="utf-8")
