"""Capture the spatial edge uses at both projection stages plus the exact face integrals."""
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
CURVE = runpy.run_path(str(HERE / 'variable-circular.py'))['ENTRY'].split('  emit(1u);')[0]
USES = r"""
  auto edges = [&](SmTArray<SmEdgeuse*>& uses) {
      emit(unsigned(uses.GetSize()));
      for (ULONG i=0; i<uses.GetSize(); ++i) {
          auto* edge = uses[i]->GetEdge();
          const auto* spline=dynamic_cast<const SmBSplineCurve*>(edge->GetCurve());
          if (!spline) abort();
          emit(unsigned(uses[i]->GetOrientation()!=SM_OT_SAME));
          emit(double((SmApproxTol3d)edge->GetTolerance()));
          emit(double(edge->GetInterval().GetMin()));
          emit(double(edge->GetInterval().GetMax()));
          record(*spline);
      }
  };
"""
MASS = r"""
  if (GetSurface()->GetType()==SmBSplineSurface_TYPE) {
      auto* pFilletSurface = dynamic_cast<const SmBSplineSurface*>(GetSurface());
      if (!pFilletSurface) abort();
      @curve@
      @uses@
      emit(5u);
      @net@
      SmTArray<SmLoopuse*> loops;
      GetUpwardFaceuse()->GetLoopuses(loops);
      if (loops.GetSize()!=1) abort();
      SmTArray<SmEdgeuse*> uses;
      loops[0]->GetEdgeuses(uses);
      edges(uses);
      emit(dSign);
      emit(dEstimatedArea);
      emit(dOriginDistance);
      emit(crOriginOfComputation.x);
      emit(crOriginOfComputation.y);
      emit(crOriginOfComputation.z);
      emit(dDesiredAccuracy);
      emit(unsigned(sUVCurves2.GetSize()));
      for (ULONG i=0; i<sUVCurves2.GetSize(); ++i) record(*sUVCurves2[i]);
      emit(dTotalArea);
      emit(dTotalVolume);
  }
"""


def instrument(text, net, vertices=False):
    """Append observations to a temporary SmFace translation unit only."""
    marker = '    rdDeltaArea = dTotalArea;'
    site = '          loops[i]->GetEdgeuses(uses);'
    if text.count(marker) != 1 or text.count(site) != 1:
        raise ValueError('Review the two face observation sites')
    uses = USES
    if vertices:
        uses = uses.replace('emit(unsigned(uses.GetSize()));', 'emit(7u); emit(unsigned(uses.GetSize()));')
        uses = uses.replace('record(*spline);', """record(*spline);
          const auto* vertex=uses[i]->GetVertexuse()->GetVertex();
          const auto point=vertex->GetPoint();
          emit(point.x);
          emit(point.y);
          emit(point.z);
          emit(double(vertex->GetTolerance()));
          emit(double(edge->GetTolerance()));
          emit(GetBrep()?double(GetBrep()->GetTolerance()):0.);
        """)
    block = CURVE[CURVE.index('  auto record'):]+uses
    first = site+'\n          {\n'+block+'\n           domain(GetUVDomain()); edges(uses);\n          }'
    second = MASS.replace('@curve@', CURVE).replace('@net@', net).replace('@uses@', uses)
    return text.replace(site, first).replace(marker, second+marker)


def trace_inputs(src, folder, net):
    """Record the input configuration before the isoparametric drop branch."""
    import hashlib
    source = (src / 'SmSurfaceDropLib.cpp').read_bytes()
    if hashlib.sha256(source).hexdigest() != 'fbf1484b0176cb02da339dd83a02161742fdaf17fd4dededcc758300e1df2954':
        raise ValueError('Review SmSurfaceDropLib revision')
    marker = '      // low work: curve dropped to surface isoParameter curve'
    text = source.decode()
    if text.count(marker) != 1:
        raise ValueError('Review drop observation point')
    probe = r"""
      if (GetType()==SmBSplineSurface_TYPE) {
          const auto* pFilletSurface=dynamic_cast<const SmBSplineSurface*>(this);
          const auto* edge=dynamic_cast<const SmBSplineCurve*>(p3dCurve);
          if(!edge || !pFilletSurface) abort();
          @curve@
          emit(6u);
          @net@
          record(*edge);
          emit(sUVDomain.GetMin().x);
          emit(sUVDomain.GetMax().x);
          emit(sUVDomain.GetMin().y);
          emit(sUVDomain.GetMax().y);
          emit(sInterval.GetMin());
          emit(sInterval.GetMax());
          emit(double(sApproxTol3d));
      }
"""
    drop = folder / 'drop.cc'
    drop.write_text('#include <vector>\n'+text.replace(marker,
                    probe.replace('@curve@', CURVE).replace('@net@', net) + marker))
    return drop
