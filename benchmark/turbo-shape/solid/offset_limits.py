"""Compare limits of local edits, tracking the current single-shell exclusions explicitly."""

import argparse
import json
from pathlib import Path

from edit_trials import measure, errors


def trials():
    yield 'enclosed_void', 1, 0, -1., 0., [984., 488., 5., 5., 5.]
    for mask in (23, 43, 60):
        yield f'separate_slabs_{mask}', 1, mask, -1., 0., [480., 200., 5., 5., 5.]
    yield 'no_wall', 1, 63, -1., 0., None
    yield 'touching_walls', 1, 2, -5., 0., None
    yield 'overlapping_walls', 1, 2, -6., 0., None
    yield 'zero_wall', 1, 2, 0., 0., None
    yield 'touching_planes', 0, 3, -5., 0., None
    yield 'flipped_planes', 0, 3, -6., 0., None
    yield 'no_selection', 0, 0, 1., 0., None
    yield 'zero_offset', 0, 2, 0., 0., None
    yield 'translation_past_stock', 2, 8, -11., 0., None
    yield 'zero_angle', 3, 60, 0., 0., None
    yield 'draft_through_axis', 3, 60, 0., 1., None
    yield 'draft_across_pull', 3, 2, 0., .5, None
    yield 'zero_sheet', 4, 0, 0., 0., None
    yield 'excessive_sheet', 5, 0, 2000000., 0., None
    yield 'vanishing_cavity', 7, 2, -5., 0., None
    yield 'negative_top_radius', 8, 4, 0., .6, None
    yield 'vanishing_radius', 6, 4, -5., 0., None
    yield 'thin_wall', 1, 2, -.0001, 0., [999.98800008, .049999200004, 5., 5., 4.000033999824]
    yield 'identity', 2, 8, 0., 0., [600., 1000., 5., 5., 5.]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('local')
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    cases = list(trials())
    lines = []
    for i, (_, kind, mask, d, angle, _) in enumerate([cases[0], *cases]):
        x = 5 if kind >= 6 else 10
        lines.append(f'{i} {kind} {x} {x} 10 {mask} {d} {angle}\n')
    stream = ''.join(lines)
    cpp, _ = measure(args.local, stream, 'offset')
    rust, _ = measure(args.reference, stream, 'offset')
    report = {}
    failed = []
    for i, (name, _, _, _, _, expected) in enumerate(cases):
        exclusion = name == 'enclosed_void' or name.startswith('separate_slabs')
        record = {'single_shell_exclusion': exclusion}
        for key, raw in [('cpp', cpp[i]), ('rust', rust[i])]:
            fields = raw.split()
            if int(fields[0]) != i+1:
                raise RuntimeError('row mismatch')
            must_refuse = expected is None or (key == 'cpp' and exclusion)
            record[key] = fields[1] if len(fields) == 2 else list(map(float, fields[4:]))
            if must_refuse:
                valid = len(fields) == 2 and fields[1].startswith('refused')
            else:
                valid = len(fields) == 9 and all(e < 1e-8 for e in errors(record[key], expected))
            if not valid:
                failed.append([name, key])
        report[name] = record
    args.output.write_text(json.dumps({'cases': report, 'failures': failed},
                                      indent=2, allow_nan=False)+'\n')
    if failed:
        raise RuntimeError(failed)
    print(len(report), 'limit cases checked')


if __name__ == '__main__':
    main()
