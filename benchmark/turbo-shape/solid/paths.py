"""Exercise exact path segments and affine stations with independent section moments."""

import math
import random

from lofts import NODES, main, values


def integral(round_section, r, a, b, radius, angle, closed):
    """Integrate the Jacobian 1 - curvature*y and section moments along a tangent path."""
    area = (math.pi if round_section else 4.)*r*r
    perimeter = (math.tau if round_section else 8.)*r
    moment = area*r*r/(4 if round_section else 3)
    length = a+b+radius*angle
    if closed:
        length += radius*math.pi
    mass = area*length
    first = [0., 0.]
    xx = yy = xy = 0.

    def add(x, y, nx, ny, k, ds):
        nonlocal xx, yy, xy
        first[0] += (area*x-k*moment*nx)*ds
        first[1] += (area*y-k*moment*ny)*ds
        xx += (area*x*x+moment*nx*(nx-2*k*x))*ds
        yy += (area*y*y+moment*ny*(ny-2*k*y))*ds
        xy += (area*x*y+moment*(nx*ny-k*(nx*y+ny*x)))*ds

    for t, w in NODES:
        add(t*a, 0., 0., 1., 0., a*w)
        co, si = math.cos(angle), math.sin(angle)
        add(a+radius*si+t*b*co, radius*(1-co)+t*b*si, -si, co, 0., b*w)
    for part in range(2 if closed else 1):
        for j in range(16):
            for t, w in NODES:
                phi = (j+t)*angle/16+part*math.pi
                nx, ny = -math.sin(phi), math.cos(phi)
                add((0. if part else a)-radius*nx, radius*(1-ny), nx, ny,
                    1/radius, w*angle*radius/16)
    x, y = [p/mass for p in first]
    xx -= mass*x*x
    yy -= mass*y*y
    xy -= mass*x*y
    zz = length*moment
    return [length*perimeter+(0 if closed else 2*area), mass, x, y, 0.,
            yy+zz, -xy, 0., -xy, xx+zz, 0., 0., 0., xx+yy]


def cases(count):
    """Alternate analytic elbows, closed racetracks, straight motion and scaled stations."""
    rng = random.Random(812649)
    for i in range(count):
        r = rng.uniform(.45, 2.)
        radius = rng.uniform(4., 8.)*r
        a = rng.uniform(3., 6.)*r
        b = rng.uniform(3., 6.)*r
        angle = math.pi/2 if i%2 else rng.uniform(.62, 1.46)
        for rounded in (False, True):
            pts = [(0., y*r, z*r) for y, z in ((-1,-1),(1,-1),(1,1),(-1,1))]
            poly = [("L", *start, *end) for start, end in zip(pts, pts[1:]+pts[:1])]
            disk = [("A", 0, 0, 0, 1, 0, 0, 0, 1, 0, r, math.tau)]
            profile = disk if rounded else poly

            def sample(kind, route, target, mode=0):
                data = [len(profile), len(route), mode]
                for segment in profile+route:
                    data.extend(segment)
                return kind+("_round" if rounded else "_square"), " ".join(map(str, data)), target

            line = ("L", 0, 0, 0, a, 0, 0)
            yield sample("translate", [line], integral(rounded, r, a, 0., radius, 0., False), 1)
            arc = ("A", a, radius, 0, 0, 0, 1, 0, -1, 0, radius)
            co, si = math.cos(angle), math.sin(angle)
            x, y = a+radius*si, radius*(1-co)
            end = ("L", x, y, 0, x+b*co, y+b*si, 0)
            yield sample("elbow", [line, (*arc, angle), end],
                         integral(rounded, r, a, b, radius, angle, False))
            route = [line, (*arc, math.pi), ("L", a, 2*radius, 0, 0, 2*radius, 0),
                     ("A", 0, radius, 0, 0, 0, 1, 0, 1, 0, radius, math.pi)]
            yield sample("loop", route, integral(rounded, r, a, a, radius, math.pi, True))
            scale = rng.uniform(.92, 1.15)
            maps = [(1, 0, 0, 0, s, 0, 0, 0, s, t*a, 0, 0) for t, s in ((0, 1), (.5, scale), (1, 1))]
            axes = ((0., 0., 0.), (0., 1., 0.), (0., 0., 1.), (1., 0., 0.))
            target = values(0 if rounded else 4, r if rounded else r*math.sqrt(2),
                            a, scale, 0., "barrel", 0., axes)
            yield sample("stations", maps, target, 2)


if __name__ == "__main__":
    main("path", cases)
