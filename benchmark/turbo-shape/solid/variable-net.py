"""Observe complete native circular surfaces together with the three input profiles."""
import argparse
from pathlib import Path
import runpy
import tempfile

CIRCULAR = runpy.run_path(str(Path(__file__).with_name('variable-circular.py')))
NET = r"""
  emit(3u);
  auto axis = [&](SmSurfParamType direction) {
      const unsigned n = pFilletSurface->GetNumberControlPoints(direction);
      const unsigned d = pFilletSurface->GetDegree(direction);
      emit(n);
      emit(d);
      std::vector<double> knots(n + d + 1);
      if (pFilletSurface->GetKnotsExpert(direction, 0, n+d, knots.data()) != SM_SUCCESS) abort();
      for (double k : knots) emit(k);
      return n;
  };
  const unsigned nu = axis(SM_SP_U);
  const unsigned nv = axis(SM_SP_V);
  std::vector<double> points;
  points.reserve(3 * nu * nv);
  for (unsigned v = 0; v < nv; ++v) {
      for (unsigned u = 0; u < nu; ++u) {
          SmPoint3d point;
          double weight;
          if (pFilletSurface->GetControlPoint(SM_CP_NON_RATIONAL,u,v,point,weight) != SM_SUCCESS) abort();
          points.push_back(point.x);
          points.push_back(point.y);
          points.push_back(point.z);
      }
  }
  if (fwrite(points.data(),sizeof(double),points.size(),stderr)!=points.size()) abort();
"""

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'library', 'reference', 'output'):
        parser.add_argument(name, type=Path)
    with tempfile.TemporaryDirectory() as directory:
        CIRCULAR['run'](parser.parse_args(), Path(directory), NET)
