"""Record the actual SMLib inputs and outputs around circular section generation."""
import argparse
import csv
import hashlib
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
HASH = '14837a8f3a279906470ab9c67478dc2fba316952c8ee41043ec67d8662af175f'

ENTRY = r"""
  auto emit = [](auto x) {
      if (fwrite(&x, sizeof(x), 1, stderr) != 1) abort();
  };
  auto record = [&](const SmBSplineCurve& spline) {
      const unsigned n = spline.GetNumberControlPoints();
      const unsigned degree = spline.GetDegree();
      emit(n);
      emit(degree);
      std::vector<double> knots(n + degree + 1);
      if (spline.GetKnotsExpert(0, n + degree, knots.data()) != SM_SUCCESS) abort();
      for (double k : knots) emit(k);
      for (unsigned i = 0; i < n; ++i) {
          SmPoint3d point;
          double weight;
          if (spline.GetControlPoint(SM_CP_NON_RATIONAL, i, point, weight) != SM_SUCCESS) abort();
          emit(point.x);
          emit(point.y);
          emit(point.z);
      }
  };
  emit(1u);
  emit(dThisApproxTol3d);
  record(rCenterLine);
  record(rRail1Curve);
  record(rRail2Curve);
"""
EXIT = r"""
      emit(2u);
      emit(unsigned(sCrossSections.GetSize()));
      for (unsigned i = 0; i < sCrossSections.GetSize(); ++i) {
          emit(double(sParametersOfCrossSections[i]));
          record(*sCrossSections[i]);
      }
"""


def run(args, folder, surface=None):
    src = (args.source / 'src/SmFilletStandardSolver.cpp').read_bytes()
    if hashlib.sha256(src).hexdigest() != HASH:
        raise ValueError('Unexpected SMLib revision')
    text = src.decode()
    start = text.index('SmStatus SmCircularCrossSectionFSG::CreateSurfaceFromCurves')
    a = text.index('  SmTArray<double> sBreaks;', start)
    b = text.index('      // Build the Skinned Surface to interpolate crossSections', a)
    if surface is not None:
        b = text.index('  rpFilletSurface = pFilletSurface;', b)
    solver = folder / 'solver.cc'
    solver.write_text('#include <vector>\n' + text[:a] + ENTRY + text[a:b] + (surface or EXIT) + text[b:])
    driver = folder / 'driver.cc'
    marker = 'std::cout << row.id_;'
    driver.write_text((HERE / 'variable-smlib.cc').read_text().replace(
        marker, 'unsigned tag[] = {0, unsigned(row.id_)}; fwrite(tag, sizeof(tag), 1, stderr); ' + marker))
    exe = folder / 'observe'
    subprocess.run(['clang++', '-std=c++20', '-O2', '-DNDEBUG', '-ffp-contract=off',
                    '-isystem', args.source / 'inc', '-I', args.source / 'src', '-I', HERE,
                    driver, solver, args.library, '-lz', '-o', exe], check=True)

    def observe(batch):
        data = ''.join(case['input'] + '\n' for case in batch).encode()
        result = subprocess.run([exe], input=data, capture_output=True, check=True)
        if result.stdout != subprocess.check_output([args.reference], input=data):
            raise ValueError('Observer changed the original result')
        return result.stderr

    with args.output.open('wb') as stream, ThreadPoolExecutor(max_workers=4) as pool:
        for group in ('sweeps', 'holdout'):
            with (HERE / f'variable-step-{group}.csv').open() as source:
                cases = list(csv.DictReader(source))
            for data in pool.map(observe, [cases[i:i+32] for i in range(0, len(cases), 32)]):
                stream.write(data)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'library', 'reference', 'output'):
        parser.add_argument(name, type=Path)
    with tempfile.TemporaryDirectory() as directory:
        run(parser.parse_args(), Path(directory))
