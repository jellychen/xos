"""Drill a hole through a block, check the result and undo the edit."""

from math import isclose, pi, sin

from turbo_shape import convert, soup, surface

block = convert.soup_to_surface(soup.cube(2))
original = surface.snapshot(block)
cutter = convert.soup_to_surface(soup.cylinder(0.5, 4, sides=32))
drilled = surface.boolean.difference(block, cutter)
report = surface.doctor.inspect(drilled)
if not report["clean"] or not surface.commit(block, drilled):
    raise RuntimeError("Drilling failed")

# The cutter is an inscribed 32-gon. Use its actual area for the volume check.
expected = 8 - 32 * 0.5 ** 2 * sin(2 * pi / 32)
volume = surface.volume(block)
if not isclose(volume, expected, rel_tol=1e-5):
    raise RuntimeError("Unexpected volume")

model = convert.surface_to_soup(block)
data = soup.io.dumps(model, "glb")
print(f"{model.face_count} faces, volume {volume:.6f}, GLB {len(data)} bytes")
if not surface.commit(block, original) or not surface.shares_state(block, original):
    raise RuntimeError("Rollback failed")
