"""Validate face edits against closed-form mass properties and the pinned Rust kernel."""

from math import hypot, pi, prod, tan
import random

import edit_trials


SEED = 230179
NAMES = ('offset', 'shell', 'transform', 'draft', 'thicken', 'symmetric',
         'round_offset', 'round_shell', 'round_draft')
# Each bit maps to a physical face. Remove the three selections that leave disjoint plates.
PAIRS = ((32, 8), (4, 16), (1, 2))
CONNECTED = tuple(i for i in range(1, 63) if 63-i not in (3, 20, 40))


def block(dims, mask, d):
    """Return area, volume, centroid and area of caps held fixed during shelling."""
    size = [x + d*((mask & a != 0)+(mask & b != 0)) for x, (a, b) in zip(dims, PAIRS)]
    center = [x/2-d*(mask & a != 0) for x, (a, _) in zip(size, PAIRS)]
    vol = prod(size)
    held = sum(vol/x*((mask & a == 0)+(mask & b == 0)) for x, (a, b) in zip(size, PAIRS))
    return [sum(2*vol/x for x in size), vol, *center, held]


def cylinder(dims, mask, d):
    r = dims[0] + d*(mask & 4 != 0)
    low = -d*(mask & 1 != 0)
    high = dims[2]+d*(mask & 2 != 0)
    cap = pi*r*r
    return [2*(cap+pi*r*(high-low)), cap*(high-low), 0., 0., (high+low)/2,
            cap*((mask & 1 == 0)+(mask & 2 == 0))]


def wall(shape, dims, mask, d):
    """Subtract the cavity volume and moments, cancelling both inner cap footprints."""
    stock, moved = shape(dims, mask, 0.), shape(dims, mask, d)
    outer, inner = (stock, moved) if d < 0 else (moved, stock)
    volume = outer[1]-inner[1]
    center = [(outer[1]*outer[k]-inner[1]*inner[k])/volume for k in (2, 3, 4)]
    return [outer[0]+inner[0]-2*inner[5], volume, *center]


def taper(dims, mask, delta, slope):
    """Simpson integration is exact for cubic first moments of linear sections."""
    x, y, z = dims
    a, b = x+delta, y
    c = a + slope*z*((mask & 8 != 0)+(mask & 32 != 0))
    e = b + slope*z*((mask & 4 != 0)+(mask & 16 != 0))
    weights = [a*b, (a+c)*(b+e), c*e]
    area = a*b+c*e
    for j in range(2):
        width = ((b+e)/2, (a+c)/2)[j]
        area += sum(width*hypot(z, slope*z if bit & mask else 0.) for bit in PAIRS[j])
    t = (.5*weights[1]+weights[2])/sum(weights)
    return [area, z*sum(weights)/6, (a+t*(c-a))/2-t*slope*z*(mask & 32 != 0),
            (b+t*(e-b))/2-t*slope*z*(mask & 4 != 0), t*z]


def cases(count, family):
    rng = random.Random(SEED)
    for i in range(count):
        kind = NAMES.index(family) if family else i % len(NAMES)
        index = i if family else i//len(NAMES)
        dims = [rng.uniform(6., 18.) for _ in range(3)]
        x, y, z = dims
        d = rng.choice((-1, 1))*rng.uniform(.05, 1.2)
        angle = rng.choice((-1, 1))*rng.uniform(.01, .12)
        mask = 0
        if kind == 0:
            mask = index % 63+1
            expected = block(dims, mask, d)[:5]
        elif kind == 1:
            mask = CONNECTED[index % len(CONNECTED)]
            expected = wall(block, dims, 63-mask, d)
        elif kind == 2:
            mask = 8
            expected = taper(dims, mask, d, tan(angle))
        elif kind == 3:
            mask = 4*(1+index % 15)
            expected = taper(dims, mask, 0., -tan(angle))
        elif kind in (4, 5):
            expected = [2*(x*y+(x+y)*abs(d)), x*y*abs(d), x/2, y/2, d/2 if kind == 4 else 0.]
        elif kind == 6:
            mask = 1+index % 7
            expected = cylinder(dims, mask, d)[:5]
        elif kind == 7:
            mask = 1+index % 3
            expected = wall(cylinder, dims, 7-mask, d)
        else:
            mask = 4
            r = x-z*tan(angle)
            q = x*x+x*r+r*r
            expected = [pi*(x*x+r*r+(x+r)*hypot(z,x-r)), pi*z*q/3, 0., 0.,
                        z*(x*x+2*x*r+3*r*r)/(4*q)]
        yield NAMES[kind], ' '.join(map(str, (kind, *dims, mask, d, angle))), expected


if __name__ == '__main__':
    edit_trials.main(__doc__, NAMES, cases, SEED, 'offset')
