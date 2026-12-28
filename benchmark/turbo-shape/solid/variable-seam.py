"""Observe the upward edge-use seam branch on the fixed SMLib revision."""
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
CURVE = runpy.run_path(str(HERE / 'variable-flux.py'))['CURVE']
HASH = 'd117c7b53f010a699a73384907d4c23fbc2bdb078f09a3e97dfaa5a8d685505e'
SEAM = r"""
              {
                  const auto* pFilletSurface=dynamic_cast<const SmBSplineSurface*>(pSurface);
                  if (!pFilletSurface || GetFaceuse()->GetOrientation()==SM_OT_OPPOSITE) abort();
                  @curve@
                  @net@
                  record(dynamic_cast<const SmBSplineCurve&>(*pEdge->GetCurve()));
                  record(dynamic_cast<const SmBSplineCurve&>(*pUVCurve1));
                  record(dynamic_cast<const SmBSplineCurve&>(*pUVCurve2));
                  emit(unsigned(GetOrientation()==SM_OT_OPPOSITE));
                  emit(double(pEdge->GetTolerance()));
                  emit(observedUV.x);
                  emit(observedUV.y);
                  emit(dAngBinU1);
                  emit(dAngBinU2);
                  emit(dAngBinV1);
                  emit(dAngBinV2);
              }
"""


def cache_probe(args, folder):
    """Verify the lifetime of the UV edges independently from the seam observer."""
    src = args.source / 'src'
    raw = (src / 'SmFace.cpp').read_bytes()
    if hashlib.sha256(raw).hexdigest() != runpy.run_path(str(HERE / 'variable-restrict.py'))['HASH']:
        raise ValueError('Review SmFace revision')
    text = raw.decode()
    start = text.index('  // get current edgeuse->EndWeights', text.index('SmStatus sm_FixUVTrimCurves'))
    text = text[:start]+r"""
  if(pSurface->GetType()==SmBSplineSurface_TYPE) {
    fprintf(stderr,"gap %.17g cache %d vertex %.17g %.17g %.17g uv %.17g %.17g orig %.17g %.17g %.17g %.17g trim %d %.17g %d %.17g\n",
        dUVDistBetween,int(pVertexFaceGap!=nullptr),sVertexPoint.x,sVertexPoint.y,sVertexPoint.z,
        sUVVertex.x,sUVVertex.y,sUVCurr.x,sUVCurr.y,sUVPrev.x,sUVPrev.y,
        int(bCurrSuccess),dTCurrNew-dTCurr,int(bPrevSuccess),dTPrevNew-dTPrev);
  }
"""+text[start:]
    start = text.index('  if ( ! bHaveTrimmingCurves )', text.index('SmStatus SmFace::CreateOrientedTrimBoundary'))
    text = text[:start]+r"""
  if(GetSurface()->GetType()==SmBSplineSurface_TYPE)
    fprintf(stderr,"cached %d %.17g %.17g\n",int(bHaveTrimmingCurves),GetUVDomain().GetMin().x,GetUVDomain().GetMax().x);
"""+text[start:]
    face = folder / 'cache.cc'
    face.write_text(text)
    exe = folder / 'observe'
    subprocess.run(['clang++', '-std=c++20', '-O2', '-DNDEBUG', '-ffp-contract=off',
                    '-isystem', args.source / 'inc', '-I', src, '-I', HERE,
                    HERE / 'variable-smlib.cc', face, args.archive, '-lz', '-o', exe], check=True)
    return exe


def build(args, folder):
    src = args.source / 'src'
    raw = (src / 'SmEdgeuse.cpp').read_bytes()
    if hashlib.sha256(raw).hexdigest() != HASH:
        raise ValueError('Review SmEdgeuse revision')
    text = raw.decode()
    begin = text.index('SER( EvaluateBinormal( sEdgeDomain.Evaluate(0.48765)')
    end = text.index('else if ( dAngTanU1 < dTwoDeg', begin)
    end = text.index('// failed to choose one seam curve', end)
    block = text[begin:end].replace('&sTangent ));', '&sTangent, NULL, &observedUV ));')
    marker = 'if ( dAngTanV1 < dTwoDeg'
    block = block.replace(marker, SEAM.replace('@curve@', CURVE).replace('@net@', NET)+marker)
    for second in (0, 1):
        remove = f'sUVCurves.RemoveAt({1-second},1);'
        if block.count(remove) != 2:
            raise ValueError('Review seam choices')
        block = block.replace(remove, f'{{ unsigned choice={second}; fwrite(&choice,4,1,stderr); }}'+remove)
    edge = folder / 'seam.cc'
    edge.write_text('#include <vector>\n'+text[:begin]+'SmPoint2d observedUV; '+block+text[end:])
    marker = 'std::cout << row.id_;'
    driver = folder / 'driver.cc'
    driver.write_text((HERE / 'variable-smlib.cc').read_text().replace(
        marker, 'unsigned tag[] = {0, unsigned(row.id_)}; fwrite(tag, sizeof(tag), 1, stderr); '+marker))
    exe = folder / 'observe'
    subprocess.run(['clang++', '-std=c++20', '-O2', '-DNDEBUG', '-ffp-contract=off',
                    '-isystem', args.source / 'inc', '-I', src, '-I', HERE, driver, edge,
                    args.archive, '-lz', '-o', exe], check=True)
    return exe


def run(args, folder):
    exe = cache_probe(args, folder) if args.cache else build(args, folder)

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
    parser.add_argument('--cache', action='store_true')
    with tempfile.TemporaryDirectory() as directory:
        run(parser.parse_args(), Path(directory))
