"""Integrate correlated Smith GGX over visible slopes. Requires NumPy only.

The runtime reads the resulting grid without any integration or sampling.
The integrals use projected slope space, with a separate interval on either
side of the reflection horizon. No source tables or random samples are inputs.
"""

import argparse
from pathlib import Path

import numpy as np
from numpy.polynomial.legendre import leggauss


def interval(n):
    """Return Gauss-Legendre nodes and integration weights for [0, 1]."""
    x, weight = leggauss(n)
    return 0.5 * (1 + x), 0.5 * weight


def integrate(rough, mu, eta, order):
    """Return reflected energy, glass energy and mean normalized Fresnel.

    For slope radius alpha*tan(t), the projected normal distribution is
    sin(2t) dt dphi/(2 pi). Multiply by the positive projected view cosine
    divided by the projected normal cosine and the Smith normalization.
    The common denominator cancels when evaluating G2 / G1.
    """
    alpha = rough[None, :, None, None] ** 2
    mu = mu[:, None, None, None]
    a2 = alpha**2
    projected = np.sqrt(a2 + (1 - a2) * mu**2)
    # Reflection symmetry halves the azimuthal domain. Split at cos(phi)=0
    # to resolve the narrow visible wedge near grazing incidence.
    u, wu = interval(order)
    phi = np.concatenate([u, 1 + u]) * (0.5 * np.pi)
    x = np.cos(phi)[:, None] * np.sqrt(1 - mu**2)
    weights = np.tile(wu, 2)[:, None] * (0.5 * wu)
    # Reflection stays above the horizon while mu*(1-s*s)+2*x*s > 0.
    stop = np.arctan2(mu, alpha * (np.hypot(x, mu) - x))
    limit = np.arctan2(mu, -alpha * x).clip(max=np.pi / 2)

    def smith(z):
        """Conditional visibility of a scattered ray with positive cosine z."""
        z = np.maximum(z, 0)
        return (mu + projected) * z / (projected * z + mu * np.sqrt(a2 + (1 - a2) * z**2))

    if eta is not None and abs(eta - 1) < 1e-4:
        # Equal indices are a singular straight-through event, with no Fresnel layer.
        shape = (len(mu), len(rough))
        return np.ones(shape), np.zeros(shape)
    # Split at changes in refraction support. The square root at the
    # critical angle otherwise introduces a large bias in the exit grid.
    spans = [(0, stop, True), (stop, limit, False)]
    if eta is not None and eta < 1:
        critical = np.sqrt(1 - eta**2)
        center = np.arctan2(x, mu)
        radius = np.arccos(np.minimum(1, critical / np.hypot(x, mu)))

        def slope_angle(angle):
            theta = np.clip(angle, 0, np.pi / 2)
            return np.arctan2(np.sin(theta), alpha * np.cos(theta))

        begin = slope_angle(center - radius)
        end = slope_angle(center + radius)
        crossing = np.arctan2(x - np.sqrt(np.maximum(0, x*x + mu*mu - critical**2)), mu * alpha)
        crossing = np.clip(crossing, begin, end)
        cuts = [np.zeros_like(stop), begin, crossing, end, limit]
        spans = []
        for lo, hi in zip(cuts, cuts[1:]):
            # Only the reflected part survives outside the critical-angle cone.
            low, high = np.minimum(lo, limit), np.minimum(hi, limit)
            spans.append((np.minimum(low, stop), np.minimum(high, stop), True))
            spans.append((np.maximum(low, stop), np.maximum(high, stop), False))

    glass, factor = 0, 0
    for start, end, visible in spans:
        span = end - start
        t = start + span * u
        st, ct = np.sin(t), np.cos(t)
        dot = np.maximum(mu * ct + x * alpha * st, 0)
        density = weights * span * 4 * st * dot / (mu + projected)
        length = np.hypot(ct, alpha * st)
        cosine, nz = np.clip(dot / length, 1e-15, 1), ct / length
        if visible:
            reflected = smith(2 * cosine * nz - mu)
            energy = (density * reflected).sum(axis=(-1, -2))
            if eta is None:
                return energy
        else:
            reflected = 0

        # Integrate both branches explicitly, including total internal reflection.
        ct_eta = np.sqrt(np.maximum(eta**2 - 1 + cosine**2, 0))
        perpendicular = (ct_eta - cosine) / (ct_eta + cosine)
        parallel = (ct_eta - eta**2 * cosine) / (ct_eta + eta**2 * cosine)
        fresnel = 0.5 * (perpendicular**2 + parallel**2)
        # The Smith projected area depends on the absolute departure cosine.
        transmitted = smith(np.abs(mu + (ct_eta - cosine) * nz) / eta)
        glass += (density * (fresnel * reflected + (1 - fresnel) * transmitted)).sum(axis=(-1, -2))
        if visible:
            f0 = ((eta - 1) / (eta + 1))**2
            ramp = np.clip((fresnel - f0) / (1 - f0), 0, 1)
            factor += (density * ramp).sum(axis=(-1, -2))
    return glass, factor


def grids(order):
    """Pack regular endpoint grids with roughness as the fastest varying index."""
    u, weight = interval(2 * order)

    def directions(n):
        """Include quadrature directions for the independent hemispherical average."""
        knots = np.linspace(0, 1, n).clip(min=1e-4)
        return knots, np.concatenate([knots, u])

    rough, mu = directions(32)
    reflection = np.concatenate([integrate(rough, part, None, 2 * order)
                                 for part in np.array_split(mu, 12)])
    yield "Reflection by roughness and view cosine", reflection[:32]
    yield "Cosine-weighted reflection", (2 * u * weight) @ reflection[32:]
    rough, mu = directions(16)
    # Squared Fresnel amplitude is the normal-incidence power reflectance.
    q = np.linspace(0, 1, 16).clip(1e-4, 0.99) ** 2
    iors = (1 + q) / (1 - q)
    for name, indices in [("Entering", iors), ("Exiting", 1 / iors)]:
        # Bound scratch memory by integrating eight view directions at a time.
        def slab(eta):
            parts = [integrate(rough, block, eta, order) for block in np.array_split(mu, 10)]
            return tuple(np.concatenate(component) for component in zip(*parts))

        glass, factors = map(np.asarray, zip(*(slab(eta) for eta in indices)))
        yield name + " glass by roughness, view cosine and relative IOR", glass[:, :16]
        yield name + " glass cosine-weighted average", (2 * u * weight) @ glass[:, 16:]
        if name == "Entering":
            yield "Dielectric layer Fresnel interpolation", factors[:, :16]


def generate(order):
    """Quantize to UNORM16 after integration and write the renderer's private header."""
    lines = ["""/**
 * @file ggx-energy-data.h
 * @brief Deterministic visible-slope integrals from benchmark/nerion-render/ggx-quadrature.py.
 */

#ifndef NXR_RENDER_TRACER_GGX_ENERGY_DATA_H
#define NXR_RENDER_TRACER_GGX_ENERGY_DATA_H

#include <array>
#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Directional and average single-scatter energies in unsigned normalized form.
 */
// clang-format off
inline constexpr std::array<std::uint16_t, 13856> kGgxEnergyData{"""]
    count = 0
    for label, values in grids(order):
        if not np.isfinite(values).all() or values.min() < -1e-6 or values.max() > 1.001:
            raise ValueError(f"Invalid energy for {label}: {values.min()} to {values.max()}")
        lines.append(f"    // {label}. Offset {count}.")
        codes = np.rint(np.clip(values, 0, 1) * 65535).astype(int).reshape(-1, 8)
        lines.extend("    " + ", ".join(f"{c:5d}" for c in row) + "," for row in codes)
        count += values.size
    if count != 13856:
        raise ValueError("Unexpected grid size")
    lines.append("""};
// clang-format on

}  // namespace XOS::Nerion::Detail

#endif
""")
    return "\n".join(lines)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--order", default=32, type=int)
    args = parser.parse_args()
    args.output.write_text(generate(args.order), encoding="utf-8")
