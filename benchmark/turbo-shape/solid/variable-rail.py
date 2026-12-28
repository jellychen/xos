"""Observe TrimRailCurves before projection, before knot snapping and after trimming."""
import argparse
import csv
import hashlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
CURVE = runpy.run_path(str(HERE / 'variable-flux.py'))['CURVE']
HASH = '5e170c38eeec1720384e6218a81b9d6446fa5a5c8ae6383e9541a331bc93a79f'


def build(args, folder):
    src = args.source / 'src'
    raw = (src / 'SmFilletGeom.cpp').read_bytes()
    if hashlib.sha256(raw).hexdigest() != HASH:
        raise ValueError('Review SmFilletGeom revision')
    text = raw.decode()
    pos = text.index('SmStatus SmFilletGeom::TrimRailCurves')
    start = text.index('          double dDist;', text.index('if (sPnt0.DistanceBetween(sPnt1) > dAppTol)', pos))
    mid = text.index('              if ( dNumSolutions < 1 )', start)
    end = text.index('          SER(p3DRailCurve->Trim(sTrimIvl))', mid)
    stop = text.index('\n', end)
    initial = CURVE + """
          emit(1u);
          emit(unsigned(ii));
          emit(dAppTol);
          emit(unsigned(pV0->IsProcessed()));
          emit(unsigned(pV1->IsProcessed()));
          for (auto p : {sPnt0,sPnt1}) {emit(p.x); emit(p.y); emit(p.z);}
          record(*p3DRailCurve);
"""
    candidates = """
              emit(unsigned(dNumSolutions));
              for(unsigned k=0;k<dNumSolutions;k++) {
                  emit(sSolutions[k].m_vStart[0]);
                  emit(sSolutions[k].m_vStart.m_dSolutionValue);
              }
"""
    result = """
          emit(dParam1);
          emit(dParam2);
          record(*p3DRailCurve);
"""
    geom = folder / 'geom.cc'
    geom.write_text('#include <vector>\n'+text[:start]+initial+text[start:mid]+candidates+
                    text[mid:stop]+result+text[stop:])
    marker = 'std::cout << row.id_;'
    main = folder / 'main.cc'
    main.write_text((HERE / 'variable-smlib.cc').read_text().replace(
        marker, 'unsigned tag[] = {0, unsigned(row.id_)}; fwrite(tag, sizeof(tag), 1, stderr); '+marker))
    exe = folder / 'observe'
    subprocess.run(['clang++', '-std=c++20', '-O2', '-DNDEBUG', '-ffp-contract=off',
                    '-isystem', args.source / 'inc', '-I', src, '-I', HERE, main, geom,
                    args.archive, '-lz', '-o', exe], check=True)
    return exe


def run(args, folder):
    exe = build(args, folder)

    def observe(batch):
        data = ''.join(row['input']+'\n' for row in batch).encode()
        result = subprocess.run([exe], input=data, capture_output=True, check=True)
        if result.stdout != subprocess.check_output([args.reference], input=data):
            raise ValueError('Changed reference output')
        return result.stderr

    with args.output.open('wb') as out, ThreadPoolExecutor(max_workers=4) as pool:
        for group in ('sweeps', 'holdout'):
            with (HERE / f'variable-step-{group}.csv').open() as source:
                cases = list(csv.DictReader(source))
            for data in pool.map(observe, [cases[i:i+32] for i in range(0, len(cases), 32)]):
                out.write(data)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'archive', 'reference', 'output'):
        parser.add_argument(name, type=Path)
    with tempfile.TemporaryDirectory() as directory:
        run(parser.parse_args(), Path(directory))
