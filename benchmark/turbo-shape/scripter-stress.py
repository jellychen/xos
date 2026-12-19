"""Run long-lived Python modeling transactions with independent analytic oracles."""

import gc
from math import isclose
from time import perf_counter

from turbo_shape import boolean, convert, soup, surface, tris


def check_box(index):
    """Each of the first 32768 consecutive indices yields a distinct dyadic box."""
    width = 1 + (index % 32) / 16
    height = 1 + (index // 32 % 32) / 16
    depth = 1 + (index // 1024 % 32) / 16
    volume = width * height * depth
    base = soup.cube(width, height, depth)
    control = soup.from_data(
        soup.vertices(base),
        soup.faces(base),
        vertex_uv=[(j, 1 + j) for j in range(8)],
        corner_uv=[(j, index + j) for j in range(24)],
    )
    mesh = convert.soup_to_surface(control)
    assert isclose(surface.volume(mesh), volume, rel_tol=2e-6), index
    initial = surface.snapshot(mesh)
    for selection in ([-1], [9999], [0, 0], []):
        try:
            surface.extrude(mesh, selection, 0.5)
        except (IndexError, TypeError, OverflowError):
            continue
        raise AssertionError((index, selection))
    assert surface.shares_state(mesh, initial), index

    # Face 2 is the positive Z cap. A uniform offset adds one exact prism.
    candidate = surface.extrude(mesh, [2], 0.25)
    expected = width * height * (depth + 0.25)
    assert isclose(surface.volume(candidate), expected, rel_tol=2e-6), index
    assert surface.commit(mesh, candidate), index
    assert surface.commit(mesh, initial) and surface.shares_state(mesh, initial), index
    rebuilt = convert.surface_to_soup(mesh)
    assert soup.vertex_uv(rebuilt) == soup.vertex_uv(control), index
    assert sorted(soup.corner_uv(rebuilt)) == soup.corner_uv(control), index
    assert surface.doctor.inspect(mesh)["clean"], index

    # A half-width translation has known overlap, independent of the boolean implementation.
    if index % 10 == 0:
        left = convert.surface_to_solid(mesh)
        right = convert.soup_to_solid(soup.translate(base, (width / 2, 0, 0)))
        for op, factor in ((boolean.union, 1.5), (boolean.difference, 0.5),
                           (boolean.intersection, 0.5)):
            result = convert.solid_to_surface(op(left, right))
            assert surface.doctor.inspect(result)["clean"], index
            assert isclose(surface.volume(result), factor * volume, rel_tol=1e-5), index
    if index % 100 == 0:
        triangle = tris.from_soup(rebuilt)
        assert tris.inspect(triangle)["closed"], index
        report = tris.quadrangulate(triangle, report=True)
        assert report["watertight"] and report["volume_error"] < 1e-5, index
        actual = surface.volume(convert.soup_to_surface(report["mesh"]))
        assert isclose(actual, volume, rel_tol=1e-5), index


if not __debug__:
    raise RuntimeError("The stress test requires Python assertions")
start = perf_counter()
for case in range(10000):
    check_box(case)
    if (case + 1) % 1000 == 0:
        gc.collect()
        print(f"{case + 1} boxes passed in {perf_counter() - start:.3f} s", flush=True)
