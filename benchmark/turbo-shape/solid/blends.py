"""Check exact edge edits against section integrals and independently selected SolidCore edges."""

from itertools import product
from math import hypot, pi, prod, sqrt, tan
import random

import edit_trials


SEED = 347291
NAMES = ('chamfer', 'round', 'chord', 'distances', 'angle', 'each', 'rim', 'torus',
         'angle_flip', 'distances_flip')
CORNERS = tuple(product((0, 1), repeat=3))
# Edges are identified by the two endpoints in the unit box, in axis-major order.
EDGES = tuple((axis, p) for axis in range(3) for p in CORNERS if not p[axis])


def corners(k, rounded):
    """Removed volume, surface area left, and lost first moments in a unit corner cube.

    For two edges the surviving square has side z or sqrt(2z-z*z) at height z.
    Three bevels leave the region with every pairwise sum at least one.
    Three rounds leave one octant of a ball centered at the opposite corner.
    """
    if k == 2:
        if rounded:
            return 1/3, 2., 3*pi/32-1/6, 1/12
        return 2/3, sqrt(2), 7/24, 1/4
    if rounded:
        m = .5-pi/6+pi/16
        return 1-pi/6, pi/2, m, m
    return .75, 3*sqrt(2)/4, 31/96, 31/96


def box(dims, edges, radii, kind, other):
    """Partition the edge neighborhoods into nonoverlapping strips and vertex cubes."""
    rounded = kind in (1, 2, 5)
    loss = 1-pi/4 if rounded else .5
    moment = 5/6-pi/4 if rounded else 1/6
    arc = pi/2 if rounded else sqrt(2)
    volume = prod(dims)
    area = sum(2*volume/x for x in dims)
    first = [volume*x/2 for x in dims]
    incident = {p: [] for p in CORNERS}

    def remove(v, p, center):
        nonlocal volume
        volume -= v
        for j in range(3):
            first[j] -= v*(dims[j]-center[j] if p[j] else center[j])

    for (axis, p), radius in zip(edges, radii):
        r = radius/sqrt(2) if kind == 2 else radius
        center = [moment*r/loss]*3
        center[axis] = dims[axis]/2
        if kind in (3, 4, 8, 9):
            # Only horizontal edges are selected here. At the bottom the upright
            # wall faces more upward than the cap. The top reverses that order.
            a, b = r, other if kind in (3, 9) else r*tan(other)
            if bool(p[2]) != (kind >= 8):
                a, b = b, a
            center[2], center[1-axis] = a/3, b/3
            area -= dims[axis]*(a+b-hypot(a,b)) + a*b
            remove(.5*a*b*dims[axis], p, center)
            continue
        length = dims[axis]-2*r
        area -= length*r*(2-arc)
        remove(loss*r*r*length, p, center)
        for end in (0, 1):
            tip = list(p)
            tip[axis] = end
            incident[tuple(tip)].append((axis, r))

    for p, picks in incident.items():
        if not picks:
            continue
        axis, r = picks[0]
        if len(picks) == 1:
            v, patch = loss, 1-loss+arc
            center = [moment*r/v]*3
            center[axis] = r/2
        else:
            assert all(d == r for _, d in picks)
            v, patch, parallel, perpendicular = corners(len(picks), rounded)
            center = [perpendicular*r/v]*3
            for direction, _ in picks:
                center[direction] = parallel*r/v
        area -= (3-patch)*r*r
        remove(v*r**3, p, center)
    return area, volume, *(m/volume for m in first)


def rim(radius, height, r, rounded, ends):
    """Rotate a triangle or square minus a quarter disk with its mixed moment."""
    a = 1-pi/4 if rounded else .5
    m = 5/6-pi/4 if rounded else 1/6
    xy = 19/24-pi/4 if rounded else 1/24
    length = pi/2 if rounded else sqrt(2)
    line_moment = pi/2-1 if rounded else length/2
    lost = 2*pi*r*r*(radius*a-r*m)
    z = r*(radius*m-r*xy)/(radius*a-r*m)
    volume = pi*radius**2*height
    center = (volume*height/2-sum(lost*(height-z if top else z) for top in ends))
    volume -= len(ends)*lost
    area = 2*pi*radius*(radius+height)
    area -= len(ends)*2*pi*r*((2-length)*radius+r*(line_moment-.5))
    return area, volume, 0., 0., center/volume


def cases(count, family):
    rng = random.Random(SEED)
    for i in range(count):
        kind = NAMES.index(family) if family else i % len(NAMES)
        dims = [rng.uniform(4., 16.) for _ in range(3)]
        d = min(dims)*rng.uniform(.035, .24)
        other = d*rng.uniform(.4, 1.5) if kind in (3, 9) else rng.uniform(.3, 1.)
        if kind in (6, 7):
            ends = rng.choice(((0,), (1,), (0, 1)))
            picks = [(0., dims[0], dims[2]*top, d) for top in ends]
            expected = rim(dims[0], dims[2], d, kind == 7, ends)
        else:
            if kind in (0, 1, 2):
                # Exhaust every nonempty subset before repeating, change the
                # dimensions every time, and scramble the order of construction.
                index = i if family else i//len(NAMES)
                mask = 1+(index*3643+113*kind) % 4095
                chosen = [e for j, e in enumerate(EDGES) if mask & (1 << j)]
            elif kind == 5:
                base = 4*rng.randrange(3)
                chosen = list(EDGES[base:base+4])
            else:
                chosen = [rng.choice(EDGES[:8])]
            rng.shuffle(chosen)
            radii = [d*rng.uniform(.4, 1.2) if kind == 5 else d for _ in chosen]
            picks = [(*(dims[j]*(.5 if j == axis else p[j]) for j in range(3)), radius)
                     for (axis, p), radius in zip(chosen, radii)]
            expected = box(dims, chosen, radii, kind, other)
        data = (kind, *dims, d, other, len(picks), *(v for pick in picks for v in pick))
        yield NAMES[kind], ' '.join(map(str, data)), expected


if __name__ == '__main__':
    edit_trials.main(__doc__, NAMES, cases, SEED, 'blend')
