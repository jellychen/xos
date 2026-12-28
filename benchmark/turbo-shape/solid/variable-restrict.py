"""Observe full input nets, UV control polygons and trimmed nets in SmFace::ShrinkGeometry."""
import argparse
import csv
import hashlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
NET = runpy.run_path(str(HERE / 'variable-net.py'))['NET']
HASH = '6a991a19e85f4e078d36d5caf0a6212f903c8688bb79509e19e9fe380e630580'
OBSERVE = r"""
  auto* sheet = dynamic_cast<SmBSplineSurface*>(pSurface);
  auto emit = [](auto value) {
      if (fwrite(&value,sizeof(value),1,stderr)!=1) abort();
  };
  auto record = [&](SmBSplineSurface* pFilletSurface) {
      @net@
  };
  auto domain = [&](const SmExtent2d& box) {
      emit(box.GetMin().x);
      emit(box.GetMax().x);
      emit(box.GetMin().y);
      emit(box.GetMax().y);
  };
  if (sheet) {
      emit(4u);
      record(sheet);
      SM_PTR_ARRAY(loops,SmLoopuse,32);
      SM_PTR_ARRAY(uses,SmEdgeuse,64);
      GetUpwardLoopuses(loops);
      emit(unsigned(loops.GetSize()));
      for (ULONG i=0;i<loops.GetSize();++i) {
          loops[i]->GetEdgeuses(uses);
          emit(unsigned(uses.GetSize()));
          for (ULONG j=0;j<uses.GetSize();++j) {
              const auto* curve=uses[j]->GetUVTrimCurve();
              const unsigned count=curve->GetNumberControlPoints();
              emit(count);
              for (unsigned k=0;k<count;++k) {
                  SmPoint3d pt;
                  double w;
                  if(curve->GetControlPoint(SM_CP_NON_RATIONAL,k,pt,w)!=SM_SUCCESS) abort();
                  emit(pt.x);
                  emit(pt.y);
              }
          }
      }
      domain(sFaceDomain);
  }
"""


def run(args, folder):
    src = args.source / 'src'
    raw = (src / 'SmFace.cpp').read_bytes()
    if hashlib.sha256(raw).hexdigest() != HASH:
        raise ValueError('Unexpected SmFace revision')
    text = raw.decode()
    pos = text.index('  if( !sFaceDomain.IsContainedBy(sSurfDomain))',
                     text.index('SmStatus SmFace::ShrinkGeometry()'))
    end = text.index('  this->RemoveUVTrimCurves();', pos)
    result = '  if (sheet) { domain(GetUVDomain()); record(sheet); }\n'
    face = folder / 'face.cc'
    face.write_text('#include <vector>\n' + text[:pos] + OBSERVE.replace('@net@', NET)
                    + text[pos:end] + result + text[end:])
    extra = []
    if args.edges or args.tolerances or args.vertices:
        flux = runpy.run_path(str(HERE / 'variable-flux.py'))
        face.write_text(flux['instrument'](face.read_text(), NET, args.vertices))
        if args.tolerances:
            extra.append(flux['trace_inputs'](src, folder, NET))
    marker = 'std::cout << row.id_;'
    driver = folder / 'driver.cc'
    driver.write_text((HERE / 'variable-smlib.cc').read_text().replace(
        marker, 'unsigned tag[] = {0, unsigned(row.id_)}; fwrite(tag, sizeof(tag), 1, stderr); ' + marker))
    exe = folder / 'observe'
    subprocess.run(['clang++', '-std=c++20', '-O2', '-DNDEBUG', '-ffp-contract=off',
                    '-isystem', args.source / 'inc', '-I', src, '-I', HERE, driver, face, *extra,
                    args.library, '-lz', '-o', exe], check=True)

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
    parser.add_argument('--tolerances', action='store_true')
    parser.add_argument('--vertices', action='store_true')
    parser.add_argument('--edges', action='store_true')
    with tempfile.TemporaryDirectory() as directory:
        run(parser.parse_args(), Path(directory))
