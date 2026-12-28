"""Generate paired rotation polynomials from independent approximations and Darwin rounding intervals."""

import math
import numpy as np
from numpy.polynomial import Chebyshev, Polynomial


def fit(sine):
    """Minimize absolute error for cos(sqrt(z)) or sinc(sqrt(z)) on the first octant."""
    domain = [0, (np.pi / 4) ** 2]
    # The omitted Taylor terms are smaller than 1e-28 throughout this interval.
    series = Polynomial([(-1) ** i / math.factorial(2 * i + int(sine)) for i in range(13)])
    tail = series.convert(kind=Chebyshev, domain=domain)
    # Exchange the residual only to preserve precision near each extremum.
    tail.coef[:5] = 0.0
    nodes = np.cos(np.arange(6) * np.pi / 5)[::-1]
    for _ in range(5):
        t = (nodes + 1) * domain[1] / 2
        matrix = np.polynomial.chebyshev.chebvander(nodes, 4)
        signs = (-1.0) ** np.arange(6)
        update = np.linalg.solve(np.column_stack([matrix, signs]), tail(t))
        error = tail - Chebyshev(update[:5], domain=domain)
        roots = error.deriv().roots()
        inner = np.sort(roots.real[(roots.imag == 0) & (roots.real > 0) & (roots.real < domain[1])])
        if len(inner) != 4:
            raise ValueError("Lost a paired angle extremum")
        nodes = np.r_[-1, 2 * inner / domain[1] - 1, 1]
    if np.ptp(abs(error(t))) > 1e-21:
        raise ValueError("Paired angle fit did not converge")
    result = series.coef[:5] - error.convert(kind=Polynomial).coef[:5]
    return result[::-1]


def calibrate(cosine):
    """Fit only the constant and quadratic terms to independent Darwin rounding intervals."""
    import ctypes
    import sys

    if sys.platform != "darwin":
        raise ValueError("Regenerate the joint angle approximation on the reference Apple M4 host")

    class Pair(ctypes.Structure):
        _fields_ = [("sine", ctypes.c_float), ("cosine", ctypes.c_float)]

    paired = ctypes.CDLL(None).__sincosf_stret
    paired.argtypes = [ctypes.c_float]
    paired.restype = Pair
    rows = []
    # All positive binary32 inputs in [4, 1024). This interval is disjoint from
    # the [-pi, pi] half angles of the axis-angle sweep. Query the host only
    # for arguments within 2e-12 of a final rounding boundary.
    for start in range(129 << 23, 137 << 23, 1 << 20):
        angles = np.arange(start, start + (1 << 20), dtype="u4").view("f4").astype(float)
        turns = np.rint(angles / (np.pi / 2))
        t = (angles - turns * 1.5707963267341256) - turns * 6.077100506506192e-11
        y = np.polyval(cosine, t * t)
        nearest = y.astype("f").astype(float)
        delta = (nearest + np.sign(y - nearest) * 2.0 ** -25 - y) * 1e12
        ids = np.flatnonzero(abs(delta) < 2)
        actual = [abs(getattr(paired(angles[i]), "sine" if int(turns[i]) % 2 else "cosine"))
                  for i in ids]
        sign = np.sign(actual - y[ids])
        rows.append(np.column_stack((sign * t[ids] ** 2, sign, sign * delta[ids])))
    matrix = np.vstack(rows)
    x, y = matrix[:, :2], matrix[:, 2]
    # Each sample requires a value on the same side of its rounding midpoint.
    # Penalize only unmet inequalities, decreasing the guard band as we converge.
    correction = np.zeros(2)
    for margin in [1.0, 0.25, 0.08, 0.02, 0.008, 0.004]:
        for _ in range(40):
            residual = y + margin - x @ correction
            active = residual > 0
            if not active.any():
                break
            step = np.linalg.lstsq(x[active], residual[active], rcond=None)[0]
            correction += 0.65 * step
    if len(y) < 1000 or np.max(y - x @ correction) > 0.02:
        raise ValueError("Unexpected paired rounding on the calibration host")
    cosine[-2:] += correction * 1e-12
    return cosine


if __name__ == "__main__":
    for sine in (True, False):
        print("sinc" if sine else "cos")
        print(",\n".join(format(c, ".17g") for c in (fit(True) if sine else calibrate(fit(False)))))
