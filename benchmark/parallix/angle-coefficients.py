"""Generate the portable inverse tangent polynomials for core/ir/angles.cc.

The direct fit measures rounding boundaries of the local atan2f using
independent binary32 coordinate pairs. The complementary fit minimizes
error measured in units of the output spacing of pi/2 - atan(t).
Neither fit reads Warp samples or any Parallix execution logs.
"""

import ctypes
from fractions import Fraction
import math
import sys

import numpy as np
from numpy.polynomial import Chebyshev, Polynomial


def threshold(atan2f, ratio):
    """Locate a rounding transition using ratios of exactly representable integers."""
    base = np.float32(math.atan(ratio))
    mid = (float(base) + float(np.nextafter(base, np.float32(math.inf)))) * 0.5
    center = math.tan(mid)
    bound = 2.0 * float(np.spacing(base))
    low, high = center - bound, center + bound
    for _ in range(32):
        probe = Fraction((low + high) * 0.5).limit_denominator(2**24 - 1)
        point = float(probe)
        if not low < point < high:
            break
        if atan2f(probe.numerator, probe.denominator) > base:
            high = point
        else:
            low = point
    return (low + high) * 0.5, mid, high - low


def basis(t):
    """Factor out t cubed and use a well-conditioned basis on the unit interval."""
    return np.polynomial.chebyshev.chebvander(2 * t * t - 1, 7) * t[:, None]**3


def direct():
    """Calibrate the first octant without using rounded float divisions as inputs."""
    atan2f = ctypes.CDLL(None).atan2f
    atan2f.argtypes = [ctypes.c_float, ctypes.c_float]
    atan2f.restype = ctypes.c_float
    t, mid, width = np.array([threshold(atan2f, r) for r in np.linspace(0.01, 0.999, 4096)]).T
    # Near simple rational numbers the spacing between attainable ratios grows.
    mask = width < 1.0e-14
    if mask.sum() < 256:
        raise ValueError("Insufficient independent rounding boundaries")
    values = mid[mask] - t[mask]
    matrix = basis(t[mask])
    coefficients = np.linalg.lstsq(matrix, values, rcond=None)[0]
    if abs(matrix @ coefficients - values).max() > 1.0e-14:
        raise ValueError("The local atan2f does not match the Apple M4 calibration model")
    return coefficients


def complementary():
    """Exchange nine alternating extrema of the weighted degree-17 approximation."""
    t = np.linspace(0.01, 1.0, 198001)
    target = np.arctan(t) - t
    spacing = np.spacing((np.pi / 2 - np.arctan(t)).astype("f4")).astype(float)
    matrix = basis(t)
    signs = (-1.0)**np.arange(9)
    indices = np.searchsorted(t, np.sin(np.arange(1, 10) * np.pi / 18))
    for _ in range(16):
        system = np.column_stack((matrix[indices], signs * spacing[indices]))
        coefficients = np.linalg.solve(system, target[indices])[:-1]
        error = (matrix @ coefficients - target) / spacing
        zeros = np.flatnonzero(np.diff(np.signbit(error))) + 1
        peaks = [start + abs(error[start:end]).argmax()
                 for start, end in zip([0, *zeros], [*zeros, len(t)])]
        if len(peaks) != 9:
            raise ValueError("Lost the alternating extrema")
        if np.ptp(abs(error[peaks])) < 2.0e-8:
            return coefficients
        indices = peaks
    raise ValueError("The complementary fit did not converge")


def emit(name, coefficients):
    """Print coefficients in descending order for guarded Horner evaluation."""
    powers = Chebyshev(coefficients, domain=[0, 1]).convert(kind=Polynomial)
    print(name)
    print(",\n".join(f"{c:.17g}" for c in powers.coef[::-1]))


if __name__ == "__main__":
    if sys.platform != "darwin":
        sys.exit("Regenerate on the pinned Apple M4 host with the reference math library")
    emit("kDirect", direct())
    emit("kComplementary", complementary())
