"""Generate polynomial coefficients for core/ir/gaussian.cc and core/ir/elementary.cc."""

import math

import numpy as np
from numpy.polynomial import Chebyshev, Polynomial


def inverse_complement(p):
    """Invert math.erfc on the positive half-line by monotone bisection."""
    low, high = 0.0, 20.0
    for _ in range(60):
        mid = 0.5 * (low + high)
        if math.erfc(mid) > p:
            low = mid
        else:
            high = mid
    return mid


def emit(name, fn, low, high, degree, *, wide=False):
    """Fit on Chebyshev nodes and report the rounded polynomial's sampled error."""
    domain = [low, high]
    target = np.vectorize(fn)
    polynomial = Chebyshev.interpolate(target, degree, domain=domain).convert(
        kind=Polynomial, domain=domain
    )
    dtype = np.float64 if wide else np.float32
    coefficients = polynomial.coef[::-1].astype(dtype)
    x = np.linspace(low, high, 5000)
    z = (x - (high + low) * 0.5) * (2 / (high - low))
    error = abs(target(x) - np.polyval(coefficients, z.astype(dtype))).max()
    print(f"{name} maximum sampled absolute error {error:.4g}")
    if wide:
        print(", ".join(f"{c:.17e}" for c in coefficients))
    else:
        print(", ".join(f"{c:.10e}f" for c in coefficients))


if __name__ == "__main__":
    emit("kErf", lambda x: math.erf(math.sqrt(x)) / math.sqrt(x) if x else 2 / math.sqrt(math.pi),
         0, 1, 10, wide=True)
    emit("kTail", lambda t: math.erfc(1 / t) * math.exp((1 / t) ** 2) / t,
         0.0625, 1.0625, 20, wide=True)
    emit("kInv", lambda s: inverse_complement(1 - math.sqrt(s)) / math.sqrt(s)
         if s else math.sqrt(math.pi) / 2, 0, 0.5625, 16, wide=True)
    emit("kInvTail", lambda r: inverse_complement(math.exp(-1 / (r * r))) * r,
         0.0625, 0.875, 30, wide=True)
