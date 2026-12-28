"""Check exported chamfer solids with an independent STEP importer (test-only OCP)."""

import argparse
import hashlib
import json
from math import dist, isfinite
from pathlib import Path

from OCP.BRep import BRep_Tool
from OCP.BRepCheck import BRepCheck_Analyzer
from OCP.BRepGProp import BRepGProp
from OCP.Geom import Geom_BSplineSurface
from OCP.GProp import GProp_GProps
from OCP.IFSelect import IFSelect_RetDone
from OCP.STEPControl import STEPControl_Reader
from OCP.TopAbs import TopAbs_EDGE, TopAbs_FACE, TopAbs_SOLID, TopAbs_VERTEX
from OCP.TopExp import TopExp_Explorer
from OCP.TopoDS import TopoDS


def count(shape, kind):
    explorer = TopExp_Explorer(shape, kind)
    unique = []
    while explorer.More():
        part = explorer.Current()
        if not any(part.IsSame(other) for other in unique):
            unique.append(part)
        explorer.Next()
    return len(unique)


def sample_walls(shape, values):
    """Compare the cubic support before export and after transfer at the same native grid."""
    stride = 3 * 129 * 9
    if len(values) not in (stride, 2 * stride) or not all(map(isfinite, values)):
        raise ValueError('invalid local wall samples')
    local = [values[j:j+stride] for j in range(0, len(values), stride)]
    local.sort(key=lambda points: min(points[2::3]))
    explorer = TopExp_Explorer(shape, TopAbs_FACE)
    walls = []
    while explorer.More():
        surface = BRep_Tool.Surface_s(TopoDS.Face(explorer.Current()))
        if isinstance(surface, Geom_BSplineSurface) and surface.UDegree() == 3:
            u, end, v, top = surface.Bounds()
            walls.append([surface.Value(u+(end-u)*j/128, v+(top-v)*k/8).Coord()
                          for j in range(129) for k in range(9)])
        explorer.Next()
    walls.sort(key=lambda points: min(p[2] for p in points))
    peak = 0.
    for points, grid in zip(local, walls, strict=True):
        for j, point in enumerate(grid):
            delta = dist(points[3*j:3*j+3], point)
            if not isfinite(delta):
                raise ValueError('nonfinite wall point')
            peak = max(peak, delta)
    return len(values)//3, peak


def inspect(path, expected, values):
    reader = STEPControl_Reader()
    if reader.ReadFile(str(path)) != IFSelect_RetDone or reader.TransferRoots() != 1 or reader.NbShapes() != 1:
        raise ValueError('incomplete transfer')
    shape = reader.OneShape()
    if shape.IsNull() or not BRepCheck_Analyzer(shape).IsValid():
        raise ValueError('invalid body')
    if [count(shape, kind) for kind in (TopAbs_VERTEX, TopAbs_EDGE, TopAbs_FACE, TopAbs_SOLID)] != expected:
        raise ValueError('different topology counts')
    props = GProp_GProps()
    BRepGProp.VolumeProperties_s(shape, props, 1.e-8)
    if not isfinite(props.Mass()) or props.Mass() <= 0:
        raise ValueError('invalid volume')
    return props.Mass(), sample_walls(shape, values)


def check(directory, rows, profiles):
    baseline = json.loads(Path(__file__).with_name('results').joinpath('release/rim-shell.json').read_text())
    if hashlib.sha256(rows.read_bytes()).hexdigest() != baseline['local_sha256']:
        raise ValueError('round-trip output differs from the tested shell corpus')
    digest = hashlib.sha256()
    failures = {}
    worst = (0., 0)
    valid = outside = points = 0
    wall_peak = (0., 0)
    for line, samples in zip(rows.read_text().splitlines(), profiles, strict=True):
        index, vertices, edges, faces, _, volume, _ = line.split(maxsplit=6)
        sample_id, *values = samples.split()
        if sample_id != index:
            raise ValueError('wrong wall sample order')
        path = directory / (index + '.step')
        digest.update(hashlib.sha256(path.read_bytes()).digest())
        try:
            mass, (size, peak) = inspect(path, [int(vertices), int(edges), int(faces), 1],
                                         list(map(float, values)))
        except (ValueError, RuntimeError) as error:
            failures[index] = str(error)
            continue
        valid += 1
        wall_peak = max(wall_peak, (peak, int(index)))
        points += size
        difference = abs(mass - float(volume)) / float(volume)
        worst = max(worst, (difference, int(index)))
        outside += difference > 1.e-7
    return dict(valid=valid, failures=failures, shell_sha256=baseline['local_sha256'],
                documents_sha256=digest.hexdigest(), max_relative_volume_delta=worst[0],
                wall_points=points, max_wall_distance=wall_peak[0], worst_wall_case=wall_peak[1],
                worst_case=worst[1], volume_outside_1e_7=outside)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('directory', 'rows', 'profiles', 'output'):
        parser.add_argument(name, type=Path)
    options = parser.parse_args()
    with options.profiles.open() as profiles:
        report = check(options.directory, options.rows, profiles)
    options.output.write_text(json.dumps(report, indent=2, sort_keys=True) + '\n')
    print(report)
    if report['failures'] or report['max_wall_distance'] > 1.e-7:
        raise SystemExit(1)
