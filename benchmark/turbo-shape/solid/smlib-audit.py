"""Inventory existing C++ declarations separately from the SolidCore trait mapping."""

import argparse
from collections import Counter
import csv
import hashlib
import json
import math
import runpy
from pathlib import Path


HERE = Path(__file__).resolve().parent
KERNEL = HERE.parents[2] / 'components/turbo-shape'
RESULTS = HERE / 'results/release'
REMOVING_REFERENCE = (
    'SmFilletExecutive.cpp', 'SmFilletExecutive::DoFillet',
    '434 boxes compared to standard filleting only. No WR-634 in NVIDIA. Three of five accepted results differ')
SOURCES = {
    'HeldKernel::BlendBetween': ('SmSurface.cpp', 'SmSurface::CreateBlendSurface',
                                 '576 axial and 288 skew planar rail pairs, equal G1-G3, no crown or alignment. Same-support replay exact'),
    'FilletRemoving': REMOVING_REFERENCE,
    'HeldKernel::FilletRemoving': REMOVING_REFERENCE,
    'RadiusSpline::Create': ('SmBSplineCurve.cpp', 'SmBSplineCurve::CreateCanonical',
                             '108000 accepted scalar laws, degrees 1-3. Full knots and XYZW, excluding rejection semantics'),
    'RadiusSpline::Greville': ('SmBSplineCurve.cpp', 'SmBSplineCurve::GetGrevilleAbscissae',
                               'Every abscissa of the 108000 canonical scalar laws'),
    'RadiusSpline::Evaluate': ('SmFilletExecutive.cpp', 'SmBSplineFilletLaw::Evaluate',
                               'Canonical polynomial ordinate in the unit domain before and after reflection or insertion'),
    'RadiusSpline::Reversed': ('SmBSplineCurve.cpp', 'SmBSplineCurve::ReverseParameterization',
                               'Full reflected knots and reversed controls on the unit domain'),
    'RadiusSpline::Insert': ('SmBSplineCurveNLib.cpp', 'SmBSplineCurve::InsertKnots',
                             'One distinct interior knot, N_CrvRefine left coefficient first, at most 100 controls'),
    'RadiusSpline::Jet': ('SmFilletExecutive.cpp', 'SmBSplineFilletLaw::Evaluate',
                          '6000 finite mapped points with first and second derivatives'),
    'Detail::VariableChart::Conditioned': (
        'SmNurbsCrv.cpp', 'sm_FixupKnotVector',
        '95946 sorted cubic U vectors, 4054 reversed native results rejected separately'),
    'Detail::VariableChart::Shrink': (
        'SmBSplineSurfaceNLib.cpp', 'SmBSplineSurface::TrimWithDomain',
        '4800 conditioned cubic by quadratic patches, U cuts only, all expanded knots and homogeneous poles'),
    'Detail::VariableArc': ('NL_CrvApprox.cpp', 'N_ApproxCircArcWithCrvData',
                            '1200 sections at each of 0.05% and 0.1% between 15 and 165 degrees'),
    'Detail::VariableThroughStep': (
        'SmSurfaceIntersector.cpp', 'sm_UpdateTsectPoint',
        '7901 corrected steps and cumulative parameters with native centers and trial parameters'),
    'Detail::VariableDifference': (
        'SmFilletSolver.cpp', 'SmFilletSolver::ComputePointValues',
        '160790 one-sided unit tangents with native sample pairs and absolute steps before tangent reversal'),
    'Detail::VariableSections::IncludeContacts': (
        'SmFilletStandardSolver.cpp', 'SmCircularCrossSectionFSG::CreateSurfaceFromCurves',
        'Common pole count only for 4058 orthogonal bands with 220528 original radial samples'),
    'Detail::RetryVariableStep': (
        'SmSurfaceIntersector.cpp', 'SmSurfaceIntersector::TraceCurve',
        'Growth decision and returned step for 293537 trials, including 70896 failed solves'),
    'Detail::ReverseVariableTrace': (
        'SmSurfaceIntersector.cpp', 'SmSurfaceIntersector::ReverseCurveDirection',
        'Parameter accumulation only, with 41102 native samples in 3840 reversals'),
    'Detail::VariableStation::RailControl': (
        'SmFilletIntersector.cpp', 'SmFilletIntersector::FlushCurve',
        'Incoming transverse handles of 4058 independently traced terminal spans, 3612 within 1e-7'),
    'Detail::VariableInsertions': (
        'NL_SrfAdv.cpp', 'N_MergeKnotVectors',
        '4058 clamped cubic row pairs with identical domains, both insertion lists and resulting U knots'),
    'Detail::RefineVariableTrace': (
        'SmFilletIntersector.cpp', 'SmFilletIntersector::FlushCurve',
        '2002 unbalanced split-sweep traces, exact parameter sequence, differences in extension geometry and tangents'),
    'Detail::VariableSections::Include': (
        'SmFilletStandardSolver.cpp', 'SmCircularCrossSectionFSG::CreateSurfaceFromCurves',
        'Common nonzero section count only, based on 3080 native radial pairs in 62 strips'),
    'Detail::VariableSections::Contact': (
        'SmFilletStandardSolver.cpp', 'SmCircularCrossSectionFSG::CreateSurfaceFromCurves',
        'Raw cubic controls before endpoint correction, 3080 observed and 100000 rotated frames'),
    'Detail::VariableSections::Profile': (
        'SmFilletStandardSolver.cpp', 'SmCircularCrossSectionFSG::CreateSurfaceFromCurves',
        'Fixed normalized frame. Final skin sample checks do not isolate the control polygon'),
    'HeldKernel::FilletVariable': ('SmFilletExecutive.cpp', 'SmFilletExecutive::DoFillet',
                                   '576 straight box edges. Native axial fitting, trim and overflow differ'),
    'HeldKernel::FilletVariableChain': ('SmFilletExecutive.cpp', 'SmFilletExecutive::DoFillet',
                                        '36 straight paths, including split edges. Mass and failure paths differ'),
    'HeldKernel::FilletVariableChain(fit)': (
        'SmFilletExecutive.cpp', 'SmFilletExecutive::DoFillet',
        '36 two-edge paths, 31 shared successes. Interior samples, mass and refusal paths differ'),
    'HeldKernel::FilletG2': ('SmFilletExecutive.cpp', 'SmFilletExecutive::DoFillet',
                             '148 box edits with second-order continuity. Interior controls and volume differ'),
    'HeldKernel::FilletTapered': ('SmFilletExecutive.cpp', 'SmFilletExecutive::DoFillet',
                                  '64 ledges using the SolidCraft law. SMLib is the reference for the finished round only'),
    'HeldKernel::RaiseBand': ('SmMerge.cpp', 'SmMerge::ManifoldBoolean',
                              'Composed difference and union of circular and square tubes. No direct NVIDIA lip operation. Edge seams and counts differ'),
    'HeldKernel::FilletG2Corners': ('SmFilletExecutive.cpp', 'SmFilletExecutive::DoFilleting',
                                    '60 circular and quintic three-edge junctions. Missing solids and numerical discrepancies'),
    'HeldKernel::FilletSetback': ('SmFilletExecutive.cpp', 'SmFilletExecutive::DoFilleting',
                                  '50 directed box junctions. Unresolved edits, adaptive fitting and numerical differences'),
    'ChamferVertices': ('SmMerge.cpp', 'SmMerge::ManifoldBoolean',
                        'Composed SM_BO_DIFFERENCE from grown tetrahedra. Affine boxes only, canonical loop agreement but raw coordinates differ'),
    'HeldKernel::ChamferVertices': ('SmMerge.cpp', 'SmMerge::ManifoldBoolean',
                                    'Same tetrahedral difference via retained solids, one to eight selected tips. Source histories not compared'),
    'HeldKernel::SplitSheetWhereItCuts': ('SmMerge.cpp', 'SmMerge::NonManifoldBoolean',
                                        'SM_BO_IMPRINT on finite straight-edged planar faces. A single imprinted face maps to no split locally'),
    'HeldKernel::TrimKeep': ('SmTopologySolver.cpp', 'SmTopologySolver::ShapePointSolve',
                             'Composed SM_BO_IMPRINT and SM_SO_MINIMIZE. Retained directed loops, no shared-edge or history comparison'),
    'HeldKernel::MutualTrim': ('SmMerge.cpp', 'SmMerge::NonManifoldBoolean',
                               'Two composed imprints and bounded minima. Equal spans, short tools and ties, without extension or ancestry'),
    'Surface::SkinNurbs': ('SmBSplineSurfaceNLib.cpp', 'SmBSplineSurface::CreateSkinnedSurface',
                           'Independent profiles, chord interpolation in U or V, full knot vectors, weights, degree elevation, interval changes and limits'),
    'LoftSurface': ('SmBSplineSurfaceNLib.cpp', 'SmBSplineSurface::CreateSkinnedSurface',
                    'Synchronized clamped profiles, chord interpolation in V, complete projective net and return status'),
    'HeldKernel::LoftSheet': ('SmPrimitiveCreation.cpp', 'SmPrimitiveCreation::CreateSkinPrimitive',
                              'Matched parallel planar chains without caps, G1 cuts, all directed loops, periodic rails and contact refusals'),
    'Surface::TranslateNurbs': ('SmBSplineSurfaceNLib.cpp', 'SmBSplineSurface::CreateSweepSurface',
                                '100000 translational supports, positive weights, complete knots, repeated spans and stationary paths'),
    'HeldKernel::SweepSheet': ('SmPrimitiveCreation.cpp', 'SmPrimitiveCreation::CreateCurveSweep',
                               '100800 transverse and straight follow sweeps, 20160 chains of collinear edges, 12 other cases including unsafe topology and unsupported frames'),
    'HeldKernel::SweepSheet(points)': ('SmPrimitiveCreation.cpp', 'SmPrimitiveCreation::CreateCurveSweep',
                                       'Explicit spans through PointPiece, same transcripts and refusals. Point fitting and mitres independently tested only'),
    'Surface::RevolveNurbs': ('SmBSplineSurface.cpp', 'SmBSplineSurface::CreateSurfOfRevolution',
                              '100000 rational supports including reversed UV, angular cuts, weighted profiles and axis degeneracy'),
    'HeldKernel::RevolveSheet': ('SmPrimitiveCreation.cpp', 'SmPrimitiveCreation::CreateRotationalSweep',
                                 '100440 sweeps, separate angular supports, analytic refits, periodic seam splits and contact refusals'),
    'HeldKernel::PatchEdges': ('SmBrep.cpp', 'SmBrep::CreatePlanarFaceWith3DCurves',
                               '130000 planar rims, exact support samples, ordered edge uses and UV knots, rounded poles and moments'),
    'HeldKernel::PatchEdgesOnFace': ('SmBrep.cpp', 'SmBrep::MakeFaceWithCurves',
                                     '20000 box rims on supplied planes, exact support, ordered trims and UV poles, rounded centroids'),
    'HeldKernel::ExtrudeSheet': ('SmPrimitiveCreation.cpp', 'SmPrimitiveCreation::CreateLinearSweep',
                                 '100000 ordered wall records match, four unsafe profiles refused locally and one different periodic seam'),
    'HeldKernel::PlanarFaces': ('SmBrep.cpp', 'SmBrep::CreatePlanarFacesWith3DCurves',
                                '768 open notched faces with two holes, raw support poles and directed vertices'),
    'HeldKernel::Untrim': ('SmFace.cpp', 'SmFace::DeleteInnerLoop',
                           '1536 removals plus 768 exterior restorations via SmBrep::CreateFaceFromSurface on planar sheets'),
    'HeldKernel::OffsetSurface': ('SmPlane.cpp', 'SmPlane::CreateOffsetSurface',
                                  '768 planar offsets, raw support and directed vertices after rigid trim translation'),
    'HeldKernel::OffsetFaces': ('SmBrep.cpp', 'SmBrep::LocalOperation',
                                '512 one- and two-plane translations, directed loops and positions'),
    'HeldKernel::TransformFace': ('SmBrep.cpp', 'SmBrep::LocalOperation',
                                  '763 translated, tilted or reversed planar supports'),
    'HeldKernel::Draft': ('SmBrep.cpp', 'SmBrep::LocalOperation',
                          '256 planar wall supports rotated around a bottom hinge'),
    'HeldKernel::OffsetTool': ('SmOffsetExecutive.cpp', 'SmOffsetExecutive::OffsetBrep',
                               '256 sharp whole-box offsets in both directions'),
    'HeldKernel::Shell': ('SmOffsetExecutive.cpp', 'SmOffsetExecutive::ShellBrep',
                          '602 box walls with one or two openings, 18 thin wall discrepancies'),
    'HeldKernel::Thicken': ('SmOffsetExecutive.cpp', 'SmOffsetExecutive::ShellBrep',
                            '521 one-sided sheet trials including folds, outward loops only'),
    'HeldKernel::CopyFacesByIndex': ('SmBrep.cpp', 'SmBrep::CopyFaces',
                                     '4032 box subsets, 255 octahedron subsets with 120 intentional pinch refusals'),
    'HeldKernel::RemoveFaces': ('SmBrep.cpp', 'SmBrep::RemoveFaces',
                                '3968 box complements, 254 octahedron complements with 120 intentional pinch refusals'),
    'HeldKernel::ReverseFaces': ('SmFace.cpp', 'SmFace::FlipFaceOrientation',
                                 'complete reversal of 4032 box selections, directed corner cycles and free edges'),
    'HeldKernel::UnstitchFaces': ('SmBrep.cpp', 'SmBrep::UnStitch',
                                  '4032 box selections, aggregate incidence and directed loops over all detached parts'),
    'HeldKernel::Stitch': ('SmBrep.cpp', 'SmBrep::StitchAndOrient',
                           '29968 directed shells and 29968 planar geometry samples, including seam radii and open refusals'),
    'HeldKernel::Stitch(parts)': ('SmBrep.cpp', 'SmBrep::StitchAndOrient',
                                  '4032 complete reunions of pieces with exact source identity, no spatial search'),
    'Detail::PrincipalScales': ('SmMatrix.cpp', 'SmMatrix::SVDecompose',
                                'all 21 output fields on 100000 invertible 3 by 3 inputs, unsorted'),
    'HeldBody::MergeFaces': ('SmBrep.cpp', 'SmBrep::RemoveTopologicalEdgesAndVertices',
                             '5120 selective planar merges, 2004 exact on rings and geometry, 1516 opposite'),
    'HeldBody::Moved': ('SmBrep.cpp', 'SmBrep::Transform',
                        '2048 rotated and translated boxes, vertex coordinates, zones, counts, area and volume'),
    'HeldBody::Transformed': ('SmBrep.cpp', 'SmBrep::Transform + SmBrep::Mirror',
                              '10240 boxes, 15120 ball records and 1024 oblique cylinders with differences in area and volume'),
    'Detail::PeriodicTurn::Chamfer': ('SmFilletExecutive.cpp', 'SmFilletExecutive::DoFillet',
                                      'local cylinders, directed shell correspondence, numbering and numerical differences, independent display checks'),
    'Detail::RailZone::Check': ('SmEdgeuse.cpp', 'SmEdgeuse::SetUVTrimCurve',
                                'wall contact zones of sewn circular chamfers, cylinder-specific normal-line solve and additional Bernstein bound'),
    'LinearBlendSurface': ('SmFilletIntersector.cpp', 'SmFilletIntersector::FlushCurve',
                           'from balanced contact jets to the full cubic by linear net, cylinder end cases only'),
    'FaceIntegrals::Compute': ('SmFace.cpp', 'SmFace::ComputePreciseProperties',
                               'all fields on ruled faces and native paired fillets, eight UV gaps locally rejected, variable-band-mass.csv adds 126 rejected gaps'),
    'FaceIntegrals::ComputeSelected': ('SmFace.cpp', 'SmFace::ComputePreciseProperties + SmPrecisePropertyLayout',
                                       '63 zero-thickness masks and three invalid selections per face, eight native UV gaps rejected'),
    'RimProperties::Compute': ('SmBrep.cpp', 'SmBrep::ComputePreciseProperties',
                               'outer cylinder cuts from dimensions, all face moments and totals, unsewn candidate only'),
    'TraceChamferRim': ('SmFilletIntersector.cpp', 'SmFilletIntersector::FlushCurve',
                        'cylinder end spatial rails and support trims, finished edge knots, poles and sampled gaps'),
    'ChamferRimSurface': ('SmFilletIntersector.cpp', 'SmFilletIntersector::ComputeNextPoint',
                          'dimensions only, cylindrical outer rims, numerically close, no trimmed shell claim'),
    'HeldKernel::Boolean': ('SmMerge.cpp', 'SmMerge::ManifoldBoolean',
                            'axis-aligned box pairs, union, difference and intersection, counts and aggregate properties'),
    'HeldKernel::UnionAll': ('SmMerge.cpp', 'SmMerge::ManifoldBoolean',
                             'repeated union of boxes in input order as external control, no native batch scheduling claim'),
    'HeldKernel::Chamfer': ('SmFilletExecutive.cpp', 'SmFilletExecutive::DoFillet',
                            'box segments and picked local cylinder rims, directed loops, sampled walls and mass data, numerical differences remain'),
    'HeldKernel::Fillet': ('SmFilletExecutive.cpp', 'SmFilletExecutive::DoFillet',
                           'constant radius on boxes and cylinders, counts and five mass fields'),
    'IntersectionTrace::Build': ('SmSurfaceIntersector.cpp', 'SmSurfaceIntersector::FlushCurve + sm_FlushCrv',
                                 'regular multi-station traces only, supplied stations, three cubic curves'),
    'Detail::DropJet::OffsetTangents': ('SmOffsetSurface.cpp', 'SmOffsetSurface::Evaluate',
                                        'Regular offset partials or sided zero-offset tangents, excluding pole recovery'),
    'Detail::DropJet::Velocity': ('SmSurface.cpp', 'SmSurface::DropVectors + smsurf_DropVectors',
                                 'Single vector before pole correction, Gram solve and plane fallback'),
    'Detail::DropJet::LowerSide': ('SmSurfaceDropLib.cpp', 'SmDropPt::SetProperties + SmSurface::DropCurve',
                                  'Upper-interval tangents, reversed endpoint and carried side flags on regular runs'),
    'Detail::DropIso::Find': ('SmSurfaceDropLib.cpp', 'SmSurface::DropIsoCurve',
                              'Single regular polynomial chart. Five additional seam solutions need a separate query'),
    'Detail::DropIso::Opposite': ('SmSurface.cpp', 'SmSurface::IsClosed',
                                  'Six paired positions, non-short isoparametric seams only. No seam crossing'),
    'Detail::DropLoop::Orient': ('SmFace.cpp', 'SmFace::CreateOrientedTrimBoundary',
                                 'One ordered band loop. Only proven collapsed sides can bridge parameter gaps'),
    'Detail::SampleGap': ('SmCrvOnSurf.cpp', 'SmCrvOnSurf::SurfaceCurveMaxDistanceBetween',
                          'Combined normal and lateral maxima after a regular single trim. '
                          'Excludes global retries and recovery of singular normals'),
    'Detail::DropSchedule::Tolerance': ('SmSurface.cpp', 'SmSurface::ApproxDerivativeLengths',
                                       'Regular polynomial supports and both UV tolerances in SmSurfaceDropLib.cpp'),
    'Detail::DropSchedule::Project': ('SmSurfaceDropLib.cpp', 'SmSurface::DropCurve',
                                     'Independent spline cache through cubic trim for single-chart trials, '
                                     'unordered knots and forced inaccurate spans refused'),
    'Detail::DropOrigin::Find': ('SmSurfacePointSolve.cpp', 'SmSurfPtGlobalSolver::Solve',
                                 'Open polynomial support, single active domain, no seam duplication or retry'),
    'Detail::DropWalk::BeginProjected': ('SmSurfaceDropLib.cpp', 'SmSurface::DropCurve',
                                         'Spatial spline to first UV before regular projection trials, unordered knots refused'),
    'Detail::DropWalk::Trial': ('SmSurfaceDropLib.cpp', 'SmDropPt::GetNextPoint + SmSurface::DropCurve',
                               'Native trial schedule with independent initial UV, unordered supports refused'),
    'Detail::DropWalk::Accept': ('SmSurfaceDropLib.cpp', 'sm_PopStack + SmSurface::DropCurve',
                                'Complete candidate restored instead of retaining an unrelated midpoint frame'),
    'Detail::DropStep::Solve': ('SmSurfaceDropLib.cpp', 'SmDropPt::GetNextPoint',
                               'Taylor seed and bounded local minimum before seam and pole repair, unordered knots refused'),
    'Detail::DropAccuracy::Test': ('SmSurfaceDropLib.cpp', 'SmDropPt::TestSpanAccuracy',
                                  'Quarter probes with original endpoint jets, unordered knots refused'),
    'Detail::DropSpan::Join': ('SmSurfaceDropLib.cpp', 'sm_AddToCurve + sm_FixBoundaryCurves + sm_FlushCrv',
                               'Regular continuous Hermite projections from native accepted endpoint jets'),
    'Detail::VariableCap': ('SmSurfaceIntersector.cpp',
                            'SmSurfaceIntersector::ComputeNextPoint + SmSurfaceIntersector::TestSpanAccuracy',
                            'Independent constant-U terminal sections on orthogonal two-span blends'),
    'Detail::TraceRolls': ('SmSurfaceIntersector.cpp',
                           'SmSurfaceIntersector::TraceCurve + SmSurfaceIntersector::TestSpanAccuracy',
                           'Stock-coordinate march on orthogonal quarter rolls, including terminal tangency'),
    'Detail::RailBox::Solve': ('SmFilletSolver.cpp',
                               'SmFilletSolver::RailEdgeuseIntersect + SmFilletSolver::CalcCylinderFilletGeom',
                               'Box stock to six endpoints per roll, 16960 rolls with signed zero comparison'),
    'Detail::FilletMitre::Trace': ('SmSurfaceIntersector.cpp',
                                   'SmSurfaceIntersector::ComputeNextPoint + SmSurfaceIntersector::TestPoint + SmSurfaceIntersector::FlushCurve',
                                   'Legacy local-frame fallback. The prior coordinate-plane replay had 293 different trims in 8000 junctions'),
    'Detail::RollChart::Trim': ('SmSurfOfRevolution.cpp',
                                'SmSurfOfRevolution::TrimWithDomain + SmSurfOfRevolution::UpdateAnalyticalDomain',
                                '4000 stock quarter cylinders, native V intervals supplied explicitly. Six homogeneous controls per face, generator in V'),
    'Detail::FilletChart::Create': ('SmSurfaceDropLib.cpp',
                                   'SmSurface::DropCurve + SmDropPt::TestSpanAccuracy',
                                   '4000 quarter-cylinder nets, parameter bounds, knots and oriented cubic UV controls. All 26 integrals within tolerance on each face'),
    'HeldKernel::FilletRadii': ('SmFilletExecutive.cpp', 'SmFilletExecutive::DoFillet',
                                'Axis-aligned box with two orthogonal picks. Directed loops, vertices, cubic trim, area, volume and centroid only'),
    'HeldKernel::FilletEach': ('SmFilletExecutive.cpp', 'SmFilletExecutive::DoFillet',
                               'Two orthogonal picks on 8480 axis-aligned boxes with distinct radii. Outputs match FilletRadii, with native tolerance checks'),
    'HeldKernel::FilletChord': ('SmFilletExecutive.cpp', 'SmFilletExecutive::DoFillet',
                                'constant-distance solver on boxes, counts and five mass fields'),
    'Detail::Builder::Triple': ('SmFilletCorner.cpp',
                                'SmFilletCorner::MakeAnalyticCornerSurface + sm_CreatePlanarSurface',
                                'three linear rails on convex boxes, cap endpoints via finished segment graph only'),
    'AreCoaxial': ('SmAxis2Placement.cpp', 'SmAxis2Placement::AreCoaxial',
                   'six projected distances after direction normalization on finite axis pairs'),
    'Detail::RefitNet': ('NL_CrvFit.cpp', 'N_FitCrvApproxKnots', 'two polynomial passes after N_SrfEvalPt, supplied uniform knots, all output controls, no whole-shell or RebuildSurface claim'),
    'PlanarFaces': ('SmBrep.cpp', 'SmBrep::CreatePlanarFacesWith3DCurves', 'accepted sheets only, bilinear support coordinates and ordered oriented source IDs per face and loop, no UV or tolerance equality claim'),
    'Ball': ('SmPrimitiveCreation.cpp', 'SmPrimitiveCreation::CreateSphere', 'full positive sphere, one oriented meridian, both pole vertices, homogeneous patch and edge, zone tolerance after right-handed orthogonal placement'),
    'ControlNets::Read': ('SmBSplineSurface.cpp', 'SmBSplineSurface::GetControlPointNet', 'U/V counts, rational flag, Euclidean coordinates and stored weights on tensor patches only'),
    'RecordCurve::CurvePieces': ('SmEllipse.cpp', 'SmEllipse::CreateCanonical', 'homogeneous poles and knot vectors for accepted axis-aligned ellipse trims, with SolidCore conic guard'),
    'BodyQuery::PlaneSectionRegions': ('SmBrep.cpp', 'SmBrep::CreatePlanarSectionCurves', 'unordered UV endpoints of 5760 curves on 1728 boxes without flush faces'),
    'BodyQuery::LevelsAlong': ('SmBrep.cpp', 'SmBrep::Transform + SmBrep::CalculateTightBoundingBox', 'Z limits of 4096 rigidly transformed boxes in supplied sketch frames'),
    'BodyQuery::LevelsAlongDirection': ('SmBrep.cpp', 'SmBrep::Transform + SmBrep::CalculateTightBoundingBox', 'Z limits on the same boxes with sketch axes supplied by cad-geom to the reference only'),
    'BodyQuery::ReachPast': ('SmBrep.cpp', 'SmBrep::Transform + SmBrep::CalculateTightBoundingBox', 'nonnegative upper Z extent of 4096 boxes using MakeUnitOrthoVectors'),
    'SolveSurfacePair': ('SmSurface.cpp', 'SmSurface::LocalSurfaceSolve',
                         'Four local operations on bounded tensor patches. Status, both UV pairs and distance, including signed results'),
    'Detail::FilletRoll::Create': ('SmFilletSolver.cpp', 'SmFilletSolver::CalcCylinderFilletGeom',
                                   'Constant-radius right angles with known straight rails extended at both ends. Compare fitted controls and both frames'),
    'Detail::FilletRoll::Predict': ('SmSurfaceIntersector.cpp', 'SmSurfaceIntersector::ComputePointValues',
                                    'Unit charts. Rectangle bounds and initial UV pairs from two supplied intersection stations'),
    'Detail::RollStation::Start': ('SmCone.cpp', 'SmCone::CreateIsoParametricCurve',
                                   'Bounded side generator, analytic positions and tensor derivatives. First four UVs on ordered orthogonal fillet pairs'),
    'Detail::RollStation::At': ('SmSurfaceIntersector.cpp', 'SmSurfaceIntersector::ComputePointValues',
                                'Crossing stations from known UVs. Only midpoint, oriented unit tangent and both regular parameter velocities'),
    'Detail::RollStation::Predict': ('SmSurfaceIntersector.cpp', 'SmSurfaceIntersector::ComputeNextPoint',
                                     'Ordered ClipLine2d and clamped UV pair before RefinePoint. Singular restarts excluded'),
    'Detail::RollStep::Solve': ('SmSurface.cpp', 'SmSurface::LocalSurfaceIntersect + SmSSPIntersectENFO::Evaluate',
                                'Prescribed normal and two cylindrical rolls. Initial Newton status and successful UVs only'),
    'Detail::RollCorrection::Solve': ('SmSurface.cpp', 'SmSurface::LocalSurfaceIntersect + SmSSINormalizeENFO::Evaluate',
                                      'Selected boundary candidates on two cylindrical rolls. Both corrections and final gap test'),
    'Detail::RollChart::Point': ('SmCone.cpp', 'SmCone::EvaluatePoint',
                                 'Analytic positions on right-angle rolls, including both sides of the polar cutoff'),
    'Detail::SolveRollPair': ('SmSurface.cpp', 'SmSurface::LocalSurfaceSolve',
                              'Cylindrical charts captured at 3475 calls inside ComputePointValues. Does not include constructing the parent fillets'),
    'Detail::SolveRows': ('SmMatrix.cpp', 'SmMatrix::SolveLinearSystem',
                          'Fixed five-equation array, warning flag and all five components including signed zeros'),
    'Detail::SolveSmall': ('SmMatrix.cpp', 'SmMatrix::SolveLinearSystem',
                           'three and four equations with scaled pivoting, singular rows, pivot warnings and signed zero'),
    'Detail::SolveThree': ('SmMatrix.cpp', 'SmMatrix::SolveLinearSystem', 'three equations with scaled pivoting, warnings and signed zero'),
    'DivideBody': ('SmMerge.cpp', 'SmMerge::NonManifoldBoolean', 'SM_BO_SLICE, oriented planar cuts on boxes, source tags and all incident vertex coordinates'),
    'BodyQuery::FaceInternalPoint': ('SmFace.cpp', 'SmFace::CalculateAnInternalPoint', 'all six native chart witnesses for unshifted axis-aligned boxes only'),
    'Detail::ConeAxis': ('SmCone.cpp', 'SmCone::GetApex + SmCone::GetCanonical', 'regular tilted frustums, apex coordinates, oriented axis and absolute semi-angle'),
    'SurfaceAxis': ('SmCone.cpp', 'SmCone::GetApex + SmCone::GetCanonical', 'only tagged conical charts, apex and direction toward the wider end'),
    'BodyQuery::ConeFace': ('SmCone.cpp', 'SmCone::GetApex + SmCone::GetCanonical', 'only apex, oriented axis and absolute semi-angle. Bounds, side and radius checked analytically'),
    'BodyQuery::EdgeMiddleOffset': ('SmTopologySolver.cpp', 'SmTopologySolver::ShapePointSolve', 'box edge midpoints against six trimmed box faces, minimum distance only'),
    'Detail::Unitize': ('../inc/SmVector3d.h', 'SmVector3d::Unitize(', 'direction, status and zero replacement for finite squared lengths'),
    'Detail::OrthogonalFrame': ('SmVector3d.cpp', 'SmVector3d::MakeUnitOrthoVectors', 'status and three accepted axes, including 2353 shared auxiliary Z discrepancies against X cross Y'),
    'OrthonormalAxes': ('SmVector3d.cpp', 'SmVector3d::MakeUnitOrthoVectors', 'status and first two axes for finite squared lengths, including reference fallback'),
    'LinePlaneCrossing': ('SmGeomUtility.cpp', 'smgu_LinePlaneIntersect', 'line-plane success and parameter for finite endpoints'),
    'LineLineClosest': ('SmGeomUtility.cpp', 'smgu_LineLineClosestPoint', 'success and both unbounded closest parameters'),
    'IntersectSegments': ('SmGeomUtility.cpp', 'smgu_SegmentSegmentIntersect', 'contact count and ordered points for finite endpoints and nonnegative tolerances'),
    'PlanarChart::Properties': ('SmFace.cpp', 'SmFace::ComputePreciseProperties', 'area and first moments on original oriented UV curves for box, cylinder and frustum caps'),
    'BodyQuery::PlanarFaceProperties': ('SmFace.cpp', 'SmFace::ComputePreciseProperties', 'all six axis-aligned box faces and both filled cylinder and frustum caps including tilted axes'),
    'Detail::RoundTrim::Read': ('SmFace.cpp', 'SmFace::SwapUV + SmFace::CreateOrientedTrimBoundary', 'both oriented circular cap charts, including scaled frames, stitched bounds, knots and rational poles'),
    'Detail::BoxTrim::Read': ('SmFace.cpp', 'SmFace::SwapUV + SmFace::CreateOrientedTrimBoundary', 'six oriented charts per box, frames, scales, loose bounds, UV knots and poles'),
    'BodyQuery::StoredFace': ('SmFace.cpp', 'SmFace::Point3DClassify', 'named box face hit bit after SolidCore allowance and final gap test'),
    'BodyQuery::StoredEdge': ('SmEdge.cpp', 'SmEdge::ClosestPoint', 'named box edge hit bit after SolidCore allowance, no raw parameter comparison'),
    'BodyQuery::TangentEdgeString': ('SmEdge.cpp', 'SmEdge::FindTangentEdgeString',
                                     'ordered directed uses after matching endpoints and orienting the seed on rounded boxes'),
    'BodyQuery::TangentEdge': ('SmEdgeuse.cpp', 'SmEdgeuse::IsTangentSector', 'five sampled sector checks on box edges and circular frustum rims via SmEdge::IsTangentEdge'),
    'Detail::TensorEvaluator::IsoJet': ('SmBSplineSurfaceNLib.cpp', 'SmBSplineSurface::Evaluate', 'fixed U or V, rectangular derivatives through order two on weighted supports'),
    'IntersectSurfaceLine(bounded)': ('SmSurface.cpp', 'SmSurface::GlobalLineIntersect', 'UV subdomains, signed intervals and ray, all four boundary overlaps with shared analytic misses'),
    'FitPointSet': ('SmGeomUtility.cpp', 'smgu_BestFitPlaneToPoints + smgu_BestFitLineToPoints + smgu_BestFitPointToPoints', 'all nine diagnostics with the three-dimensional Jacobi solver'),
    'FaceProjection::Closest(batch)': ('SmBSplineSurfaceNLib.cpp', 'SmBSplineSurface::Evaluate + SmBSplineSurface::EvaluatePoint', 'compose original nonzero tangent evaluation and point calls with SolidCore bounded nearest on tensor charts'),
    'Detail::TensorEvaluator::Position(net)': ('NL_SrfNurb.cpp', 'N_SrfEvalPt', 'static evaluator on single-span bilinear weighted tensors'),
    'RecognizePlane': ('SmPlane.cpp', 'SmPlane::IsNurbSurfacePlane', 'regular tensor derivatives, unscaled position tolerance, ten samples and reparameterization'),
    'SurfacePlanarity': ('SmSurface.cpp', 'SmSurface::IsPlanar', 'untrimmed standalone tensor and SmPseudoBox::IsPlanar, reference fields only'),
    'PlanarTensor': ('SmSurface.cpp', 'SmSurface::Evaluate1stDerivatives', 'compose NVIDIA midpoint derivatives with the SolidCore control hull test, not the Rust evaluator'),
    'RecognizeCircle': ('SmCircle.cpp', 'SmCircle::IsNurbCurveCircle', 'clamped positive homogeneous quadratics, SmCurve::IsArc and frame, sweep in radians'),
    'EdgeTangent': ('SmBSplineCurve.cpp', 'SmBSplineCurve::Evaluate', 'SmApiEdgeTangent sequence via SmCurve with TRUE and SmVector3d::Unitize on valid parameters'),
    'Topology::SeparateBodies': ('SmBrep.cpp', 'SmBrep::CreateOneBrepPerBody + sm_CollectNestedTopology', 'nested boxes, body order, region flags, counts and original faces of each shell'),
    'Topology::IsSheet': ('SmBrep.cpp', 'SmBrep::IsSheet', 'one oriented shell per region on connected primitive fixtures'),
    'Topology::FaceNeighbours': ('SmFace.cpp', 'SmFace::GetEdges', 'compose with SmEdge::GetFaces, remove self, sort unique face indices'),
    'LocalCurveMinimum': ('SmCurve.cpp', 'SmCurve::LocalPropertyAnalysis', 'rational speed squared and radius, status, parameter, evaluation and solver record'),
    'LocalCubicMinimum': ('SmCurve.cpp', 'SmCurve::LocalPropertyAnalysis', 'unit polynomial cubic speed squared and radius, including singular returns'),
    'CubicChordBound': ('SmGeomUtility.cpp', 'smgu_SegmentPointDistance', 'maximum of the two finite segment distances'),
    'ClassifyCubic': ('SmBSplineCurve.cpp', 'SmBSplineCurve::AssertValid', 'unit-domain polynomial cubic after SolidCore chord test'),
    'CubicPieces': ('SmBSplineCurve.cpp', 'SmBSplineCurve::AssertValid', 'recursive comparison using SolidCore midpoint restrictions and SMLib verdicts'),
    'Basis::Span': ('NL_BasisBasic.cpp', 'N_BasisFindSpan', 'finite parameters, both limits and tiny end spans'),
    'Curve::Line': ('NL_CrvNurb.cpp', 'N_CrvLineFrom2Pts', 'finite positions, including coincident endpoints'),
    'Curve::LineFromVector': ('NL_CrvNurb.cpp', 'N_CrvLineFromPtAndVector', 'finite position and sum'),
    'ReversedMetadata': ('NL_CrvNurb.cpp', 'N_CrvReverse', 'knots and weights of in-place reversal'),
    'Curve::ReversedData': ('NL_CrvNurb.cpp', 'N_CrvReverse', 'raw arrays including malformed output knots'),
    'Curve::Reversed': ('NL_CrvNurb.cpp', 'N_CrvReverse', 'checked basis construction after reflection'),
    'Surface::ReversedData': ('NL_SrfNurb.cpp', 'N_SrfReverse', 'U and V, separate and in-place, raw reflected data'),
    'Surface::Reversed': ('NL_SrfNurb.cpp', 'N_SrfReverse', 'both axes, rejects invalid reflected basis'),
    'Surface::IsoCurve': ('NL_SrfTool.cpp', 'N_SrfExtractIsoCrv', 'both directions, finite positive homogeneous nets'),
    'Surface::KnotRemovalError': ('NL_SrfTool.cpp', 'N_SrfRemoveOneKnot', 'maximum residual on all tensor lines, U and V'),
    'Surface::RemoveKnot': ('NL_SrfTool.cpp', 'N_SrfRemoveKnotConditional', 'copies and full raw tensor including partial writes'),
    'Detail::RefineSkinRow': (
        'NL_CrvAdv.cpp', 'N_CrvRefineToKnotVector',
        '100000 clamped rows, degrees 1-5, unit or varying positive weights, interior insertions'),
    'Surface::RemoveKnotsConstrained': (
        'NL_SrfTool.cpp', 'N_SrfRemoveKnotsConstraints',
        '36864 U, V and joint sweeps on cubic rails, polynomial and rational surfaces'),
    'Surface::RemoveKnots': ('NL_SrfTool.cpp', 'N_SrfRemoveAllKnots', 'U, V and UV sweeps, excludes 14 reference timeouts'),
    'Detail::BasisMaximum': ('NL_BasisBasic.cpp', 'N_BasisFindGlobalMax', 'peak value including unit fallback, no peak parameter'),
    'Detail::FindBasisExtrema': ('NL_BasisBasic.cpp', 'N_BasisFindAllSpanMaxima', 'status and span bounds including unit fallback, no peak parameter'),
    'KnotRemovalError': ('NL_CrvTool.cpp', 'N_CrvRemoveKnotMaxErr', 'one interior knot, homogeneous residual'),
    'RemoveKnot': ('NL_CrvTool.cpp', 'N_CrvRemoveKnot', 'single and multiple copies, finite nonnegative tolerance'),
    'RemoveKnots': ('NL_CrvTool.cpp', 'N_CrvRemoveKnots', 'global per-span budget on continuous clamped curves'),
    'RemoveKnotsConstrained': ('NL_CrvTool.cpp', 'N_CrvRemoveKnotsParams', 'point and derivative support, NLIB_UNUSED enabled'),
    'RemoveSmoothJoints': ('NL_CrvTool.cpp', 'N_CrvRemoveKnot', 'one copy at a time for each original full joint'),
    'WithoutSmoothJoints': ('NL_CrvTool.cpp', 'N_CrvRemoveKnot', 'full joints with extra cumulative motion bound'),
    'Surface::Jet': ('NL_SrfNurb.cpp', 'N_SrfDerivs', 'tensor orders 0 to 2, N_SrfEvalPt for order 0'),
    'Surface::SampleGrid': ('NL_SrfNurb.cpp', 'N_SrfDerivs', 'tensor grid orders 0 to 2, N_SrfEvalPt for order 0'),
    'DegreeReduced': ('NL_CrvTool.cpp', 'N_CrvReduceDegreeOnce', 'planar polynomial, no displacement limit'),
    'Surface::ReduceDegreeOnce': ('NL_SrfTool.cpp', 'N_SrfReduceDegree', 'one axis, positive inputs, native charge up to refusal'),
    'Surface::ReduceDegree': ('NL_SrfTool.cpp', 'N_SrfReduceDegreeToTol', 'alternating U and V with cumulative homogeneous error'),
    'ReduceDegreeOnce': ('NL_CrvTool.cpp', 'N_CrvReduceDegreeOnce', 'positive weights, finite budget, includes native residual on refusal'),
    'ReduceDegree': ('NL_CrvTool.cpp', 'N_CrvReduceDegree', 'repeated native tolerance subtraction, last successful result'),
    'ElevateDegree': ('NL_CrvTool.cpp', 'N_CrvElevateDegree', 'clamped curve, positive input weights, degrees 1 through 16'),
    'Surface::ElevateDegree': ('NL_SrfTool.cpp', 'N_SrfElevateDegree', 'both tensor directions, positive input weights, degrees 1 through 16'),
    'Surface::Insert': ('NL_SrfTool.cpp', 'N_SrfInsertKnot', 'single interior knot'),
    'Surface::Split': ('NL_SrfTool.cpp', 'N_SrfSplit', 'interior cut on clamped supports'),
    'Surface::Point': ('NL_SrfNurb.cpp', 'N_SrfEvalPt', 'tensor position'),
    'Surface::Partials': ('NL_SrfNurb.cpp', 'N_SrfDerivs', 'order 4'),
    'Detail::SurfaceCells': ('SmSurfaceCache.cpp', 'BuildTreeTop', 'ordered leaves of clamped positive-weight tensors'),
    'Detail::SurfaceCell::Clip': ('SmSurface.cpp', 'SmLSIGlobalSolver::LocalSolve', 'leaf intervals with both tolerances 1e-5'),
    'LocalCurvePoint': ('SmCurve.cpp', 'SmCurve::LocalPointSolve', 'bounded minimum, maximum and normal with seed'),
    'ProjectCurvePoint': ('SmCurve.cpp', 'SmCurve::DropPoint', 'natural domain, minimum, no guess, status and position'),
    'ClosestPoint': ('SmCurve.cpp', 'SmCurve::DropPoint', 'natural domain, minimum, optional result of ProjectCurvePoint'),
    'ArcLength': ('SmCurve.cpp', 'SmCurve::Length', 'in-domain positive-weight clamped curves, scalar Cash-Karp path'),
    'FindParameterAtArcLength': ('SmCurve.cpp', 'SmCurve::FindParameterAtArcLength', 'in-domain start, signed distance and past-end flag'),
    'PointAtArcLength': ('SmCurve.cpp', 'SmCurve::FindParameterAtArcLength', 'natural range, composed with Evaluate and Unitize'),
    'LengthAndMidpoint': ('SmCurve.cpp', 'SmCurve::Length', 'composed with signed half-length solve, trim clamp and EvaluatePoint'),
    'TangentAndCurvature': ('SmGeomUtility.cpp', 'smgu_FrenetFromDerivatives', 'EvaluateGeometric order two followed by Unitize'),
    'Basis::Evaluate': ('SmNurbsCrv.cpp', 'sm_BasisDerivs', 'clamped knots, both limits, orders 0 to 4'),
    'Curve::Point': ('SmBSplineCurve.cpp', 'SmBSplineCurve::EvaluatePoint', 'clamped positive weights in domain'),
    'Curve::Jet': ('SmBSplineCurve.cpp', 'SmBSplineCurve::Evaluate', 'positive weights, orders 0 to 4, exact tangents'),
    'Curve::Sides': ('SmBSplineCurve.cpp', 'SmBSplineCurve::Evaluate', 'left and right first derivatives'),
    'UVSpline::Derivatives': ('SmNurbsCrv.cpp', 'sm_CrvDerivs', 'rational and polynomial planar controls, order 4'),
    'UVSpline::Point': ('SmNurbsCrv.cpp', 'sm_CrvEval', 'rational trim, both span limits, direct endpoints'),
    'UVSpline::Jet': ('SmNurbsCrv.cpp', 'sm_CrvDerivs', 'positive weights, order 1'),
    'Curve::Segment': ('NL_CrvTool.cpp', 'N_CrvExtractCrvSeg', 'clamped rational segments'),
    'Curve::Insert': ('NL_CrvTool.cpp', 'N_CrvInsertKnot', 'curve knot insertion'),
    'Curve::Split': ('NL_CrvTool.cpp', 'N_CrvSplit', 'curve split'),
    'IntersectSurfaceLine': ('SmSurface.cpp', 'GlobalLineIntersect', 'natural tensor domain'),
    'BodyQuery::FaceLineHits': ('SmSurface.cpp', 'GlobalLineIntersect', 'isolated tensor hits'),
    'Detail::LineSolve::Intersect': ('SmSurface.cpp', 'SmLSIGlobalSolver::LocalSolve', 'first local roof hit after projection, before filtering'),
    'Detail::PolygonGuess': ('SmSurfacePointSolve.cpp', 'FindPolygonTriangleGuess', 'open tensor control triangles'),
    'Detail::VectorAngle': ('SmVector3d.cpp', 'AngleBetween', 'regular nonzero vectors'),
    'Detail::MinimizePoint': ('SmSurfacePointSolve.cpp', 'LocalPointSolve_1', 'regular biquadratic roof, bounded minimization'),
    'Detail::LineSolve::From': ('SmSurface.cpp', 'LocalCurveIntersect', 'bounded local roof refinement, prescribed seed'),
    'SolveBanded': ('NL_Math.cpp', 'N_RealMatrixLuDecompose', 'scaled positive pivots and N_RealMatrixRightForBack'),
    'BandedFactor::Solve': ('NL_Math.cpp', 'N_RealMatrixRightForBack', 'reused scaled factors, finite output'),
    'Detail::SafeQuotient': ('NL_Math.cpp', 'N_FloatOpIsBad', 'finite inputs, division'),
    'Detail::FactorBand': ('NL_Math.cpp', 'N_RealMatrixLuDecompose', 'unscaled band, including partial failure state'),
    'CurveParameters': ('NL_CrvFit.cpp', 'N_FitCalcCrvParamValues', 'Cartesian, resolved curve lengths'),
    'SurfaceParameters': ('NL_SrfFit.cpp', 'N_FitCalcSrfParamValues', 'Cartesian, including collapsed lines'),
    'CurveParameters(dvec4)': ('NL_CrvFit.cpp', 'N_FitCalcCrvParamValues', 'homogeneous, resolved curve lengths'),
    'SurfaceParameters(dvec4)': ('NL_SrfFit.cpp', 'N_FitCalcSrfParamValues', 'homogeneous, including collapsed lines'),
    'InterpolateLinear': ('NL_CrvFit.cpp', 'N_FitCrvInterp', 'degree one raw, all spacing methods'),
    'EndInterpolationBasis': ('NL_CrvFit.cpp', 'N_FitCalcKnotVectorEndDerivs + N_FitCalcKnotVectorDeriv',
                              'knots of successful fits only, both ends or either end'),
    'InterpolateWithDerivatives': ('NL_CrvFit.cpp', 'N_FitCrvDerivs', 'unit domain, explicit or estimated derivatives'),
    'InterpolateWithTangents': ('NL_CrvFit.cpp', 'N_FitCrvTangents', 'unit domain, original optional tangent routine'),
    'InterpolateWithDerivativesAt': ('NL_CrvFit.cpp', 'N_FitCrvKnotsAndDerivs', 'two ends, Cartesian and homogeneous'),
    'InterpolateWithDerivativeAt': ('NL_CrvFit.cpp', 'N_FitCrvKnotsAndDeriv', 'either end, Cartesian and homogeneous'),
    'Detail::FitLinear': ('NL_CrvFit.cpp', 'N_FitCrvInterp', 'degree one raw knots and controls'),
    'InterpolateCurve': ('NL_CrvFit.cpp', 'N_FitCrvInterp', 'Cartesian, checked basis multiplicity'),
    'InterpolateSurface': ('NL_SrfFit.cpp', 'N_FitSrfToPts', 'Cartesian U-fast grid'),
    'InterpolateCurveAt': ('NL_CrvFit.cpp', 'N_FitCrvInterpGivenParams', 'clamped Cartesian and homogeneous samples'),
    'InterpolateSurfaceAt': ('NL_SrfFit.cpp', 'N_FitSrfToPtsKnots', 'clamped Cartesian and homogeneous grid'),
}


def check_projections(reference):
    """Require exact replay and retain separate evidence for the sampled minimum failures."""
    groups = (
        ('local', 'cases', 84433, 100000, (98860, 96762, 71765), 0, 0,
         'e82b15b044b0df0fd5e328f94988fe3d26e4dc8b79c3ae1fec09e6a2fbb515a9'),
        ('local-holdout', 'cases', 77377, 10000, (9884, 9692, 7164), 0, 0,
         '44544eaf05121a98edc269c3e9628e673ea25cb955d9be80ee1da1332af2a61c'),
        ('global', 'cases', 84433, 100000, (99968,), 1, 183,
         '2d6db720c2b769e27d922b81b305bfc157d8ae52a57c0b566c76a31ba4606055'),
        ('global-holdout', 'cases', 77377, 10000, (9997,), 0, 17,
         '78afcb53f534f8b6020cc77589ccee9fc8c359d2950c8a39be24c9fa14142456'),
        ('arcs', 'arcs', 84433, 10000, (10000,), 0, 0,
         '4fbef0bea16df62ee90590ec83758f17fb1039aec8e97b329a9cd0bad329f938'),
        ('refined', 'refined_arcs', 71719, 10000, (10000,), 0, 0,
         '1ee34282c4fb87259cd64f12cec610dd4a2ad03417964b300e12c962976771a7'),
        ('spatial', 'varied_arcs', 65659, 10000, (10000,), 0, 0,
         'febbc8d0f437499c05919f18966c9d1b5c278d1b3d3448e727e3323af9b77d40'))
    files = {'local': [], 'global': []}
    passed = dict.fromkeys(files, True)
    for suffix, dataset, seed, count, hits, errors, misses, digest in groups:
        name = f'smlib-projections-{suffix}.json'
        report = json.loads((RESULTS / name).read_text())
        modes = ('global',) if len(hits) == 1 else ('minimum', 'maximum', 'normal')
        key = 'global' if len(hits) == 1 else 'local'
        files[key].append(name)
        if (report['reference'] != reference or report['dataset'] != dataset or
                report['seed'] != seed or report['count'] != count or report['input_sha256'] != digest or
                report['samples'] != dict.fromkeys(modes, count) or
                (report['native_sha256'] != report['reference_sha256']) != bool(report['different'])):
            raise ValueError(f'unexpected projection test input or coverage in {name}')
        quality = report['sampled_minimum']
        indices = quality['indices']
        empty = count*len(hits)-sum(hits)-errors
        for side in ('reference', 'native'):
            if (report['statuses'].get(side+'_empty', 0) != empty or
                    report['statuses'].get(side+'_error', 0) != errors or
                    quality['misses'].get(side, 0) != misses or
                    len(set(indices[side])) != misses or indices[side] != indices['reference']):
                raise ValueError(f'changed projection status or independent geometric evidence in {name}')
        passed[key] &= (not report['different'] and not report['shape']['failed'] and
                        report['accepted'] == dict(zip(modes, hits)))
    return {key: ('reviewed-branch' if key == 'local' else 'partial',
                  'bit-equal-samples' if passed[key] else 'different', ' + '.join(names))
            for key, names in files.items()}


def check_bands(reference):
    """Check raw factor and division streams independently from scaled complete solves."""
    name = 'smlib-bands.json'
    report = json.loads((RESULTS / name).read_text())
    if (report['reference'], report['affine_seed'], report['holdout_seed']) != (reference, 803194, 85171):
        raise ValueError('wrong band reference or seed')
    verified = {}
    for key, count, rejected, digest in (
            ('divisions', 784, 308, '9b3eaffc8465dda4aa6a502780cf08a666d906a24537ab7a9f25c6f8dbdbc622'),
            ('matrices', 20000, 5250, 'd32d4392f5fd60e687d7c0258ccf060e124553b83eac6a867a41d04a9934d329'),
            ('affine', 20000, 4182, 'fb5d375684e1654a475bcc23ebdc556e99f9b35541a36a7b4762da5eb2b65409'),
            ('boundaries', 11, 4, 'dfe8bbd9db70a7da9b894d59fbcfa525bf6990682e63ed23feba8a555c230859'),
            ('holdout', 80000, 16710, '1639e4e86360d3b0d66e685ff98f99db87337d2fa101926b512eb488ed8d34b6')):
        data = report['cases'][key]
        counts = data['counts']
        if data['input_sha256'] != digest or counts['total'] != count:
            raise ValueError('unexpected band inputs')
        verified[key] = (not data['examples'] and counts['rejected'] == rejected and
                         counts.get('accepted', counts.get('solved')) == count-rejected and
                         not counts.get('different') and not counts.get('audit_failed') and
                         data['native_sha256'] == data['reference_sha256'])
    result = {}
    for func, key in [('Detail::SafeQuotient', 'divisions'), ('Detail::FactorBand', 'matrices')]:
        result[func] = ('reviewed-branch', 'bit-equal-samples' if verified[key] else 'different', name)
    status = 'bit-equal-samples' if all(verified.values()) else 'different'
    result['SolveBanded'] = result['BandedFactor::Solve'] = ('composed', status, name)
    return result


def check_end_fit(reference):
    """Pin the workloads, both result streams and the independent checks by operation."""
    names = []
    required = {'linear', 'derivatives', 'tangents', 'both', 'start', 'end', 'weighted_both',
                'weighted_start', 'weighted_end', 'exact', 'weighted_exact'}
    totals = Counter()
    for tag, seed, count, inputs, original, flags, coverage in (
            ('extended', 68941, 67584,
             '2483342f87844d81283eb9d163e50265592ee2e3f76bbd03e8a14cc79ac8acb8',
             'a5cdb2ff1866f51a48e8e99df66de849b2cf18e1c59b18eefcfd144b512e259f',
             '9bdd41a7c6d029f7dafe517dc4c6430e7403f9d85212de605fdebb21397c473c',
             '6fa49674dfed4174d214e618f40673f9d59a3fd7798855b95f25b5d538d16a1c'),
            ('general', 78313, 11264,
             'c9d0537f5c0406c515e335c6fdaa8435a288fbaae0fcf094a9db9663886fb78a',
             '4c74e074b6014f0583ec4026fa17348fb056656a20b262acb0cebb4aaf046ecd',
             'bd7296e3930f59b89639e909aca5c9e11f13526005f73b9d7b92e2ea98b11ef5',
             '3d7b2719138532254007bf0a123978c3f18a0c03cb8c06b591683fbf58c89893'),
            ('holdout', 90133, 11264,
             'dbe4812a644339b6f603796222bf259a39c5b62888f47bc1e3043ca277047b63',
             '9b83e49c441c7a23c9b4f8c27648401ad8ce15d6d74d5719a092b16365f506c4',
             '84b4a01ff51f453a6876d3d98f18f8e0fc32bcba69760c3b0f2f90368fed7266',
             'cc8a4c52b59000254c01720d0da1c17e64361d63625e9c7c1b032c022e09861c'),
            ('modeling', 12503, 11264,
             '56a97f19d4fbada819f25661eccb7b87d02e00e180573dd2268e841fecd7a412',
             '425a169e0d12aa7c118b3a894537a55da71cfa58e82c53e9483226022d86fd61',
             '1324b67fa590b709412de40cc3095b4bf2d8b1b47ce2e98e67e843723b2db387',
             'da810dec56296d57f397b3be226e6f1d1ec031938dd6d243ff05993ffc6ae01c'),
            ('stress', 31033, 11264,
             'df8374f231b8780ebb7f1970faca61f313bafd7f1334c5de8f1c043e3eb929ec',
             'e00f62c1836b8fa9aee4c73a3bdba75e38e252923ff44edc63aed609872bc187',
             '74602fabc7b5725609f58398d5b18fd29f98288fbf70cb8552fe3e55d56b6d66',
             '77b77a7a3cd85eb8697d487366cacce2a535df395cc13496865405ffb2b37c09')):
        names.append(f'smlib-end-fit-{tag}.json')
        data = json.loads((RESULTS / names[-1]).read_text())
        groups = data['groups']
        if (data['reference'] != reference or data['seed'] != seed or data['count'] != count or
                data['modeling'] != (tag == 'modeling') or data['stress'] != (tag == 'stress') or
                data['input_sha256'] != inputs or data['checked_sha256'] != flags or
                data['reference_sha256'] != original or data['native_sha256'] != original or
                set(groups) != required or {g['calls'] for g in groups.values()} != {count//11} or
                hashlib.sha256(json.dumps(groups, sort_keys=True).encode()).hexdigest() != coverage):
            raise ValueError(f'changed end fit results or coverage in {tag}')
        for group in groups.values():
            totals.update(group)
    if totals != Counter(calls=112640, rejected=14670, stations=1580957, endpoints=116955,
                         estimated=20456, checked=67126, constructed=7283, unsafe=23540,
                         nonpositive=19971, position_failed=1187, descending=310, excess_multiplicity=2647):
        raise ValueError('changed end fit residuals or acceptance')
    evidence = ' + '.join(names)
    result = {method: ('reviewed-branch', 'bit-equal-samples', evidence)
              for method in ('InterpolateLinear', 'InterpolateWithDerivatives', 'InterpolateWithTangents',
                             'InterpolateWithDerivativesAt', 'InterpolateWithDerivativeAt')}
    result['EndInterpolationBasis'] = ('composed', 'bit-equal-samples', evidence)
    return result


def check_weighted_spacing(reference):
    """Check both axes, spacing rules, and rejection of collapsed surface directions."""
    name = 'smlib-weighted-spacing.json'
    data = json.loads((RESULTS / name).read_text())
    groups = data['groups']
    expected = {'curve_uniform': (167586, 0), 'curve_chord': (168209, 0), 'curve_centripetal': (169074, 0),
                'surface_uniform': (79360, 0), 'surface_chord': (59594, 1280), 'surface_centripetal': (69763, 640)}
    if (data['reference'] != reference or data['seed'] != 61979 or data['count'] != 30720 or
            data['input_sha256'] != '72d83d5c7a30e01b79eece548b6ee929b3ed46d8ef5faffc5d0a45fa68991b36' or
            data['reference_sha256'] != '98a317acb52f496654f9b7262e3449ec2b90611c6afd9687fc6bff2e2db8263a' or
            data['native_sha256'] != data['reference_sha256'] or groups.keys() != expected.keys() or
            any(Counter(groups[k]) != Counter(calls=5120, values=count, rejected=rejected)
                for k, (count, rejected) in expected.items())):
        raise ValueError('changed homogeneous spacing cases or results')
    return {method: ('reviewed-branch', 'bit-equal-samples', name)
            for method in ('CurveParameters(dvec4)', 'SurfaceParameters(dvec4)')}


def check_fit_knots(reference):
    """Check both sides of exact interior knots on curves and each surface axis."""
    name = 'smlib-fit-knots.json'
    data = json.loads((RESULTS / name).read_text())
    if (data['reference'] != reference or data['seed'] != 53017 or data['count'] != 11520 or
            data['input_sha256'] != '11b88fb7004b18500e1c18e65b178e7817d9312a2c3a89594d3960c83d081592' or
            data['reference_sha256'] != '9a5d5960f623633cb763d0ba2275b6c067031a9bd823c532e072fa0c590bbcad' or
            data['native']['sha256'] != data['reference_sha256']):
        raise ValueError('changed exact knot workload or output')
    if 'before' in data and data['before']['sha256'] != '391f101be39ca83b7b3c170a1bad89cec765d55579a006955ae9ad6bfbd1099b':
        raise ValueError('changed historical knot output')
    for key in ('native', 'before'):
        if key not in data:
            continue
        difference = 0 if key == 'native' else 1920
        expected = dict(calls=1920, different=difference, status=difference, rejected=960, reference_rejected=960)
        if data[key]['groups'] != {group: expected for group in
                                   ('curve', 'u', 'v', 'curve_weighted', 'u_weighted', 'v_weighted')}:
            raise ValueError('changed exact knot status')
    return name


def check_interpolation(reference):
    """Keep the public curve failures distinct from the raw linear interpolation polygon."""
    reports, names = [], []
    for suffix, seed, digest, solved, residuals, confirmed in (
            ('', 51659, 'a1ee6d84ed31f5eed7a598f3795ce386b4289cc1ee55b572a6695b510addd68e', 9624, 254, 142),
            ('-holdout', 92737, '12b9e3225ae92466ef70190cb7aa894178274b4086c2d41f5e7aa137c180e624', 9626, 230, 112),
            ('-regular', 82507, '66b71b7193f907440ed9031270eb54ef6f8b45ad8f33230d75921c1f42e1ff8f', 10080, 0, 0)):
        names.append(f'smlib-interpolation{suffix}.json')
        data = json.loads((RESULTS / names[-1]).read_text())
        regular = suffix == '-regular'
        if (data['reference'] != reference or data['seed'] != seed or data['regular'] != regular or
                data['input_sha256'] != digest or data['count'] != 10080 or
                len(data['tested']) != 6 or set(data['tested'].values()) != {1680} or
                data['linear'] != (0 if regular else 105) or sum(data['solved'].values()) != solved or
                sum(data['residual_failures'].values()) != len(data['failed_indices']) or
                len(data['failed_indices']) != residuals or sum(data['decimal_confirmed'].values()) != confirmed or
                (data['native_sha256'] != data['reference_sha256']) != bool(data['mismatches'])):
            raise ValueError('changed interpolation inputs, coverage or residual evidence')
        reports.append(data)
    result = {}
    evidence = ' + '.join(names)
    for func, groups in (
            ('InterpolateCurve', ['curve_automatic']),
            ('InterpolateSurface', ['surface_automatic']),
            ('InterpolateCurveAt', ['curve_specified', 'curve_weighted']),
            ('InterpolateSurfaceAt', ['surface_specified', 'surface_weighted'])):
        passed = all(r['native_groups'][group] == r['reference_groups'][group] and
                     not any(k.startswith(group+'_') for k in r['different'])
                     for r in reports for group in groups)
        result[func] = ('reviewed-branch', 'bit-equal-samples' if passed else 'different', evidence)
    for func, group, counts in (
            ('CurveParameters', 'curve', [1680, 1680, 1680]),
            ('SurfaceParameters', 'surface', [1620, 1620, 1680])):
        key = group+'_automatic'
        passed = ([r['parameters'][key] for r in reports] == counts and
                  all(not r['different'].get(key+'_parameters') for r in reports))
        result[func] = ('reviewed-branch', 'bit-equal-samples' if passed else 'different', evidence)
    exact = check_fit_knots(reference)
    for func in ('InterpolateCurveAt', 'InterpolateSurfaceAt'):
        algorithm, status, reports_used = result[func]
        result[func] = (algorithm, status, reports_used + ' + ' + exact)
    linear = all(not r['different'].get('curve_automatic_linear') for r in reports)
    result['Detail::FitLinear'] = ('reviewed-branch', 'bit-equal-samples' if linear else 'different', evidence)
    return result


def check_elevation(reference):
    """Keep raw bit equality, sampled drift and rejection by the separate certificate distinct."""
    files = {'curve': [], 'surface': []}
    passed = dict.fromkeys(files, True)
    for key, seed, count, samples, failed, blocked, digest in (
            ('regular', 71843, 10080, 194808, 140, 183, '16f1cccc33879bc637af0b9004bcc09b808ba12247c2e3649e9b098a00693af3'),
            ('holdout', 89089, 10080, 193846, 148, 194, '36ed95abf0a8ea990374093d702975908c5d9ffac1c42755ffb7d394f561e09c'),
            ('curves', 71843, 10080, 83736, 177, 196, 'a2b6c7bdce920ee1b3f9c456c9a59b302ce9b93d033aa575cf0dd5649b42792f'),
            ('modeling', 31153, 10080, 213798, 0, 0, '6dfad38181612e3aa9b70b16e3e7fe778dfb0c60b8d10fbd65ce61ea6661d01a'),
            ('stress', 41333, 10080, 211680, 7370, 7602, '1d91637fa68e32888f3874c5485a8de49fc15d1bf4104b25b2743078c8369aa5'),
            ('joints-regular', 549133, 4096, 32016, 0, 0, 'c38548d09dc265729320753a83e82213f200b7919f20924982af3a7a5f5c830b'),
            ('joints-irregular', 928714, 4096, 32284, 2, 4, '625f8e629b86bd1f61d1b2d8e1f55e8c13b5782e2bf2f954a291cbfa701d906e')):
        name = f'smlib-elevation-{key}.json'
        data = json.loads((RESULTS / name).read_text())
        groups = data['groups']
        expected = {'curve'} if key == 'curves' or key.startswith('joints-') else {'curve','surface_u','surface_v'}
        totals = Counter()
        for counters in groups.values():
            totals.update(counters)
        if (data['reference'] != reference or data['input_sha256'] != digest or data['seed'] != seed or
                set(groups) != expected or totals['cases'] != count or data['count'] != count or
                totals['samples'] != samples or totals['shape_failed'] != failed or
                totals['checked_rejected'] != blocked or len(data['checked_sha256']) != 64 or
                totals['rejected']+totals['checked_accepted']+blocked != count or
                bool(totals['different']) != (data['native_sha256'] != data['reference_sha256'])):
            raise ValueError('changed elevation reference, coverage or verification evidence')
        for path, counters in groups.items():
            kind = 'curve' if path == 'curve' else 'surface'
            if name not in files[kind]:
                files[kind].append(name)
            passed[kind] &= (counters['cases'] == count//len(expected) and
                             not counters.get('different') and not counters.get('unexpected_status'))
    return {func: ('reviewed-branch', 'bit-equal-samples' if passed[kind] else 'different',
                   ' + '.join(files[kind]))
            for func, kind in [('ElevateDegree', 'curve'), ('Surface::ElevateDegree', 'surface')]}


def check_reduction(reference):
    """Pin both binaries' evidence without treating matched numerical failures as safe edits."""
    files = {'once': [], 'repeated': [], 'planar': []}
    passed = dict.fromkeys(files, True)
    for key, calls, samples, rejected, changes, failed, unexpected, source, output in (
            ('general', 11088, 123381, 2732, 1912, 222, 0,
             '50a0d0352f35873cad92b108ea0d632001e66930759eff187f144efc7b0a2bb8',
             'cc4ee895daeeaaa6eb9812606760dad6d630f76325e8cb672eb6063b5b7283f6'),
            ('holdout', 11088, 121673, 2728, 1904, 221, 0,
             'a9ec0e9188a84578c782880b905aa79bb0d265a6b9d3efd32fae63bd5e0e8093',
             '61c42caf56bd493d75411aa7af938b833e791ea9321daecf0ef98e635a1b38e7'),
            ('extended', 44256, 497338, 10842, 7747, 843, 0,
             'ef7fd446824e64f3b6286d02ff171843981120f3f13945c1bb5c804392e36593',
             '58916a8bfd0c425dec0a4bd5cff1cc983cd101f35d4fe4759e63b9707fa5998f'),
            ('stress', 12288, 104036, 3950, 1032, 2, 160,
             '8858ae4042c7f5d05b88da15d88cf2ef540e8c9b5095b77fa6a5f0e72aa154f2',
             '0144cd752fb21cf241a71174f18b5a91febf6612879f090e97f607e3bad88278'),
            ('modeling', 12288, 191754, 3567, 2384, 50, 0,
             '5ef2aaf4316c5ce3c69e2451a250c55100368ad3036a5e32b758308882499a48',
             'eb15535891501dd86d8463a9b13c7491defe224f420d1ad7c1b2b1e3e380aa18'),
            ('edges', 12288, 73728, 4096, 0, 0, 0,
             'd7ceae8328dc4d3f47492153fd5312f94fe0ff5f6e39d121af92da254788e3f1',
             'ea92a44ddfb29d633de3515d4349339453c25f3d50c3d52ca413c02b1afb5275'),
            ('joints', 4096, 83549, 575, 0, 0, 0,
             '72a8960c5c27d2de35676646c9f8e5c36131629c52b476cff44e6702b2756ac9',
             'b7e499043c486767ea87c643a9f1dbcd6d362126d0e3853be649a596dcf8ca5e'),
            ('irregular', 4096, 84509, 579, 0, 0, 0,
             '4d39d81da96f0e114726e12932a746ea0cc553eb12e69ab266536fcecfdeea43',
             '68e6abf3c766922feb471bbd708759ded0858b320e2ae4511b228e8b2a828e8b')):
        name = f'smlib-reduction-{key}.json'
        record = json.loads((RESULTS/name).read_text())
        groups = record['groups']
        expected = set(files)
        if key in ('joints', 'irregular'):
            expected = {'planar'}
        if key == 'edges':
            expected = {'once'}
        totals = Counter()
        for kind, stats in groups.items():
            totals.update(stats)
            if kind != 'planar' and (
                    stats.get('checked_accepted',0) + stats.get('checked_rejected',0) +
                    stats.get('rejected',0) != stats['calls'] or len(record['checked_sha256']) != 64):
                raise ValueError('incomplete Cartesian reduction checks')
            files[kind].append(name)
            passed[kind] &= not stats.get('different') and stats['calls'] == calls//len(expected)
        if (record['reference'] != reference or set(groups) != expected or
                record['input_sha256'] != source or record['reference_sha256'] != output or
                bool(totals['different']) != (record['native_sha256'] != output) or
                (totals['calls'], totals['samples'], totals['rejected'], totals['checked_changed'],
                 totals['shape_failed'], totals['unexpected_status']) !=
                (calls, samples, rejected, changes, failed, unexpected)):
            raise ValueError(f'changed reduction evidence in {name}')
    return {name: ('reviewed-branch', 'bit-equal-samples' if passed[key] else 'different',
                   ' + '.join(files[key]))
            for name,key in [('DegreeReduced','planar'), ('ReduceDegreeOnce','once'),
                             ('ReduceDegree','repeated')]}


def check_orientation(reference):
    """Separate the native arrays from admission of a reversed curve and its use in a solid."""
    names = []
    total = Counter()
    for tag, seed, count, source, oracle, native, checked, before, coverage in (
            ('base', 61781, 16384,
             'ec28ac3718b6643c9de64c7cd68f464c63691fc63ebc83fc67412396abb96e9d',
             '3baff937c9fc81114cd1b1dc7663ed5579375d94add8af7a68780baf29b4b39a',
             '3baff937c9fc81114cd1b1dc7663ed5579375d94add8af7a68780baf29b4b39a',
             '900610981378caeb63ccf092c5d42fbeb851c87a34287bb0860e7742c9ca1949',
             'f7b959d93ab4fd607f12f836835c271dd19df5c54e799a1f183d41356c47156d',
             'ec4adb4ee7bdb8a9a29b80d7694bb33f72444bacb36f8cd3f914565b88847624'),
            ('holdout', 59167, 65536,
             '49dd73f1735047e55f77378db3bfd6dcf9bb9e7eb20792de3846d219917f601f',
             '2b097679564666f9893179f54681eaae0b5f86ed5f43c480a261c4e839ebbb44',
             '2b097679564666f9893179f54681eaae0b5f86ed5f43c480a261c4e839ebbb44',
             'f2e25a17aa1780cdd807c20ab4ec43e1fe854c47f0022b2b1b012c92264a2ef6',
             'e543bc839c0e08747a053b9a4f68ccdfe8e27482ea4122c16bbbf1f36ffe28f0',
             '8c156e1e082e54b029d05d71cfffe4c02360a6dee248c9848a327bfda1b8ee91'),
            ('stress', 8753, 8192,
             '3c336b041f6ed578f7a341f4e0d30a786daa689c2d9a2aa3c449e0d1fd9ebc3f',
             'bf110dd6bb05b96aa178223886c646f29ba86026a59c3e08a58fef578cc5173f',
             '2c5cde8c2775512332db7abb3b63d1af173704dd3a054ffcd0bcee76553679dc',
             '00af0454c6ebf7dd80a4e0216e4f25482504083a8cda1d5b0aa2b9b0e0c6a63e',
             '9eb1e818f5a7edca39bb9fa07ef78c89fd91560c37b00344b94743b120371752',
             '3c0e5d6583805f7f312d13e1c4a5eee2717dd0e8e5abac5bc21fa4a505e59479')):
        names.append(f'smlib-orientation-{tag}.json')
        data = json.loads((RESULTS / names[-1]).read_text())
        groups = {key: {s: n for s, n in v.items() if not s.startswith('old_')}
                  for key, v in data['groups'].items()}
        if (data['reference'] != reference or data['seed'] != seed or data['count'] != count or
                data['stress'] != (tag == 'stress') or data['input_sha256'] != source or
                data['reference_sha256'] != oracle or data['raw_sha256'] != oracle or
                data['native_sha256'] != native or data['checked_sha256'] != checked or
                data.get('before_sha256', before) != before or
                hashlib.sha256(json.dumps(groups, sort_keys=True).encode()).hexdigest() != coverage or
                any(not 0. <= v['error'] <= 1.e-10 for v in data['worst'].values())):
            raise ValueError(f'changed reversal, line or geometry evidence for {tag}')
        total.update(sum(map(Counter, groups.values()), Counter()))
        if 'before_sha256' in data:
            old = sum(map(Counter, data['groups'].values()), Counter())
            changed = count if tag == 'stress' else count*7//8
            if (old['old_curve'] != changed or old['old_knots'] != changed or old['old_weights'] or
                    old['old_line'] != old['coincident']):
                raise ValueError('changed historical orientation comparison')
    if total != Counter(calls=90112, accepted=82944, invalid_basis=4096, collapsed=1024, additional_refusal=2048,
                        coincident=18024, stations=248295):
        raise ValueError('changed orientation coverage')
    evidence = ' + '.join(names)
    result = {method: ('reviewed-branch', 'bit-equal-samples', evidence)
              for method in ('Curve::Line', 'Curve::LineFromVector', 'ReversedMetadata', 'Curve::ReversedData')}
    result['Curve::Reversed'] = ('reviewed-branch', 'different', evidence)
    return result


def check_limited_lines(reference):
    names = []
    for tag, count, shape, model, digest in (
        ('base', 8192, 2, 0, '9b9f938dd01940e644517c914778f69b2803b9ecd545b8bf14303d07f6a37581'),
        ('stress', 104096, 3, 0, '842b4b0a39e9f6124ef80b83f3559e88957bfcc9b2e29d5758a37e0fbfec0f42'),
        ('offset', 9096, 3, 0, 'd79ad83b6d408514d68972c0c366604208a05e31c44c52fe98e17412eaefff7c'),
        ('perimeter', 104096, 82, 79, '797070af54a44b17b2a1dee57b909afff47ccfa1c0961ebc1f5a758f7cdeecfc'),
        ('second', 104096, 72, 69, '2727a0c58c652645e12cd439313c50ecc6c2bbd6252965ad23c9dc3ba57c63e2'),
        ('corners', 8192, 3402, 0, 'df13f4ab5ae89eeafab1fad0f849c13a276a819d5d47904e151f060d1889935b'),
    ):
        names.append(f'limited-{tag}.json')
        raw = (RESULTS/names[-1]).read_bytes()
        report = json.loads(raw)
        stats = report['totals']
        hashes = report['sha256']
        if (hashlib.sha256(raw).hexdigest() != digest or report['reference'] != reference or
                stats['queries'] != count or stats['identical'] != count or
                stats['native_shape'] != shape or stats['reference_shape'] != shape or
                stats.get('native_model', 0) != model or stats.get('reference_model', 0) != model or
                report['recovered_segment'] != 126 or report['recovered_uv'] != 125 or
                hashes['native'] != hashes['smlib']):
            raise ValueError('bounded surface intersection drift')
        if model:
            failures = RESULTS/f"limited-fail-{report['seed']}.json"
            replay = json.loads(failures.read_text())
            cases = replay['cases']
            if (replay['input_sha256'] != hashes['input'] or replay['seed'] != report['seed'] or
                    len({row['index'] for row in cases}) != model or len(cases) != model):
                raise ValueError('missing short boundary intervals')
            for row in cases:
                start, end = row['expected']
                lo, hi = row['query'][10:12]
                native = row['native']
                if (native != row['smlib'] or len(native) != 2 or
                        not 0. < end[0] - start[0] < (hi - lo)/12. or
                        end[0] - native[-1][1] <= 1.e-5):
                    raise ValueError('short boundary interval changed')
    before = json.loads((RESULTS/'limited-offset-before.json').read_text())
    after = json.loads((RESULTS/'limited-offset.json').read_text())
    if (before['sha256']['input'] != after['sha256']['input'] or
            before['sha256']['smlib'] != after['sha256']['smlib'] or
            before['by_kind']['shifted']['identical'] != 4905):
        raise ValueError('baseline changed for shifted overlaps')
    return {'IntersectSurfaceLine(bounded)': ('partial', 'bit-equal-samples', ', '.join(names))}


def check_iso_jets(reference):
    name = 'iso-jets.json'
    raw = (RESULTS/name).read_bytes()
    report = json.loads(raw)
    hashes = report['sha256']
    if (hashlib.sha256(raw).hexdigest() != '6a5c1d9b2143d63ffd2ecb8c1937a36052546df763ea0ea61767306ff5d65810' or
            report['reference'] != reference or hashes['native'] != hashes['smlib'] or
            report['totals'] != dict(boundary=50000, interior=50000)):
        raise ValueError('isoparametric derivative drift')
    return {'Detail::TensorEvaluator::IsoJet': ('reviewed-branch', 'bit-equal-samples', name)}


def check_piece_witnesses(reference):
    name = 'piece-sides.json'
    raw = (RESULTS/name).read_bytes()
    report = json.loads(raw)
    if (hashlib.sha256(raw).hexdigest() != '57920c38b4711ce43e697dc771539d915e85fb0a54b1aa53039c6688c0ba0a91' or
            report['smlib'] != reference.split()[-1] or report['points'] != 6*2048 or
            report['solidcraft'] != '2e34587e1c246dbce92b509ae07a7022344798c8' or
            report['boxes'] != 1024 or report['faces'] != 15360):
        raise ValueError('internal point or ordered plane split drift')
    return {'BodyQuery::FaceInternalPoint': ('partial', 'bit-equal-samples', name)}


def check_round_picks(reference):
    before = json.loads((RESULTS/'round-picks-before.json').read_text())
    for name, count, digest in (
            ('round-picks.json', 8192, '5c16bd983b9ffe0dca3fc432bf893984271d13bef47121a8438ea60ff0c038e9'),
            ('round-picks-hold.json', 2048, '1da30bf7248d5029418715103c21a3c9e7574b96540c8ad8a19dad4eec7b44e0')):
        raw = (RESULTS/name).read_bytes()
        report = json.loads(raw)
        if (hashlib.sha256(raw).hexdigest() != digest or report['smlib'] != reference.split()[-1] or
                report['solidcraft'] != '2e34587e1c246dbce92b509ae07a7022344798c8' or
                report['box_edges'] != 12*count or report['cone_faces'] != 2*count or
                report['cylinder_ends'] != 2*count or report['bit_differences'] or report['outside']):
            raise ValueError('wall and edge comparison drift')
        if name == 'round-picks.json' and (
                before['bit_differences'] != {'edge_middle': 66} or
                any(before['sha256'][k] != report['sha256'][k] for k in ('input', 'solidcore'))):
            raise ValueError('box distance baseline drift')
    evidence = 'round-picks.json + round-picks-hold.json'
    return {key: (status, 'bit-equal-samples', evidence) for key, status in (
        ('Detail::ConeAxis', 'reviewed-branch'), ('SurfaceAxis', 'reviewed-branch'),
        ('BodyQuery::ConeFace', 'partial'), ('BodyQuery::EdgeMiddleOffset', 'partial'))}


def check_frames(reference):
    raw = (RESULTS/'frames.json').read_bytes()
    report = json.loads(raw)
    if (hashlib.sha256(raw).hexdigest() !=
            'abfb8415e3f8f6ca02ef63726933f417f7cdc45104f8570fc8a7fdf7b36fb1d5' or
            report['reference'] != reference or report['count'] != 100000 or
            report['statuses'] != {'accepted': 86453, 'rejected': 13547} or
            report['differences'] or report['sha256']['native'] != report['sha256']['smlib'] or
            report['axes_failures'] or report['maximum_axes_error'] > 1.e-12 or
            report['geometric_failures'] != {'almost_parallel': 2353}):
        raise ValueError('direction or frame comparison drift')
    return {key: ('reviewed-branch', 'bit-equal-samples', 'frames.json') for key in
            ('Detail::Unitize', 'Detail::OrthogonalFrame', 'OrthonormalAxes')}


def check_planar_contacts(reference):
    raw = (RESULTS/'segments.json').read_bytes()
    segments = json.loads(raw)
    if (hashlib.sha256(raw).hexdigest() !=
            '5ce5fdb0d7de77e6e55277cdfc34e4fe88b30b9d11248ce10d904c65d1505d0c' or
            segments['reference'] != reference or segments['count'] != 100000 or
            segments['differences'] or segments['sha256']['native'] != segments['sha256']['smlib']):
        raise ValueError('segment comparison drift')
    result = {key: ('reviewed-branch', 'bit-equal-samples', 'segments.json') for key in
              ('LinePlaneCrossing', 'LineLineClosest', 'IntersectSegments')}
    raw = (RESULTS/'centroids.json').read_bytes()
    caps = json.loads(raw)
    hashes = caps['sha256']
    if (hashlib.sha256(raw).hexdigest() !=
            '3add9bb1276319b6e2d45bb3b32c9b1c2f06cda354c377a96f4c0f47ec83f0d1' or
            caps['reference'] != reference or caps['count'] != 4096 or caps['outside'] or
            caps['replay_differences'] or hashes['replay'] != hashes['smlib'] or
            caps['bit_differences'] or hashes['native'] != hashes['smlib']):
        raise ValueError('planar property comparison drift')
    before = json.loads((RESULTS/'centroids-before.json').read_text())
    if (before['bit_differences'] != {'cylinder': 1365, 'frustum': 1365} or
            any(before['sha256'][k] != hashes[k] for k in ('input', 'uv', 'smlib'))):
        raise ValueError('mixed cap baseline drift')
    before = json.loads((RESULTS/'round-caps-before.json').read_text())
    for name, bodies, digest in (
            ('round-caps.json', 4096, '9a957eddafe2fcfa992dfc790e01dcba37bc64a4fb6b842bca2c4e95742d9a80'),
            ('round-holdout.json', 16384, 'dcf0c22f74ba13875fc17ed0930a273b98e487fbc3f95ccff024532d2ec1eff9'),
            ('round-near.json', 29520, '7343fe8213bff07ee5ff24c04a263d3f79e96e49fd78c88a0a3eb920049f8b9a'),
            ('round-tilt.json', 4096, '622b43501ffa9053a3c48a6e879660525e0618adcc2865829ed974dcf9e3e742'),
            ('round-tilt-hold.json', 16384, '9a4d36620b4ac86fe29c70b4ac69a07df5212ee48b20bfdd0ca9a331adee61e3'),
            ('round-tilt-stress.json', 29520, 'c687a5cf7b6cbc66b9a558615c0dae958b69dd85b35f634bd9ac8598600a00da')):
        raw = (RESULTS/name).read_bytes()
        data = json.loads(raw)
        hashes = data['sha256']
        if (hashlib.sha256(raw).hexdigest() != digest or data['reference'] != reference or
                data['bodies'] != bodies or data['caps'] != 2*bodies or data['chart_fields'] != 61 or
                data['bit_differences'] or data['outside'] or hashes['local_chart'] != hashes['smlib_chart'] or
                hashes['native'] != hashes['smlib'] or hashes['replay'] != hashes['smlib']):
            raise ValueError('circular trim and moment comparison drift')
        if name == 'round-caps.json' and (
                sum(before['bit_differences'].values()) != data['caps'] or
                any(before['sha256'][k] != hashes[k] for k in ('input', 'uv', 'smlib'))):
            raise ValueError('round cap baseline drift')
        if name == 'round-tilt.json':
            baseline = (RESULTS/'round-tilt-before.json').read_bytes()
            old = json.loads(baseline)
            if (hashlib.sha256(baseline).hexdigest() !=
                    '97cc69db506dbe5d97650a34f166c2195ff7135c93ffd11b41ca1e83e983d411' or
                    any(old['sha256'][k] != hashes[k] for k in ('input', 'uv', 'smlib', 'smlib_chart'))):
                raise ValueError('tilted cap baseline drift')
    inputs = set()
    for report, checksum in (
            ('box-charts.json', '2c1803a8122ea6b0d3bec593eda74cfa11277d7efa15326d85e6a885d2ffd435'),
            ('box-faces.json', '131278b79bcb92071a2d4bff57e4df1484f1bb05d2eb0daa17aff1bc7d862f99')):
        raw = (RESULTS/report).read_bytes()
        data = json.loads(raw)
        inputs.add(data['sha256']['input'])
        if (hashlib.sha256(raw).hexdigest() != checksum or data['reference'] != reference or
                data['boxes'] != 20000 or data['faces'] != 120000 or data['differences'] or
                data['sha256']['native'] != data['sha256']['smlib'] or
                (data['fields'] != 71 if report == 'box-charts.json' else data['outside'])):
            raise ValueError('box chart or moment comparison drift')
    if len(inputs) != 1:
        raise ValueError('inconsistent box inputs')
    result['Detail::BoxTrim::Read'] = ('reviewed-branch', 'bit-equal-samples', 'box-charts.json')
    result['PlanarChart::Properties'] = ('reviewed-branch', 'bit-equal-samples', 'centroids.json')
    evidence = 'round-caps.json + round-holdout.json + round-near.json'
    evidence += ' + round-tilt.json + round-tilt-hold.json + round-tilt-stress.json'
    result['Detail::RoundTrim::Read'] = ('reviewed-branch', 'bit-equal-samples', evidence)
    result['BodyQuery::PlanarFaceProperties'] = ('reviewed-branch', 'bit-equal-samples',
                                                'centroids.json + box-faces.json + '+evidence)
    return result


def check_picks(reference):
    raw = (RESULTS/'picks.json').read_bytes()
    report = json.loads(raw)
    hashes = report['sha256']
    if (hashlib.sha256(raw).hexdigest() !=
            '1fee021fbec056e8a15dec3c6d72ffa2ad75eecc223cc41d8200db28ad3881d7' or
            report['reference'] != reference or report['picks'] != 100000 or
            report['rust_picks'] != 100000 or report['cones'] != 4096 or
            report['native_order_changes'] != 61 or hashes['native'] != hashes['smlib'] or
            hashes['native_cones'] != hashes['smlib_cones'] or
            hashes['native_picks'] != hashes['rust_picks'] or
            any(v for k, v in report.items() if k.endswith('_differences'))):
        raise ValueError('pick comparison drift')
    return {key: ('partial', 'bit-equal-samples', 'picks.json') for key in
            ('BodyQuery::StoredFace', 'BodyQuery::StoredEdge', 'BodyQuery::TangentEdge')}


def check_point_sets(reference):
    names = []
    for tag, count, digest in (
        ('base', 4096, '75b0dcaa6ed826733ad48c1b0af2a6dc4dc7cf23b96178d6e5fca4aad457cf40'),
        ('stress', 100000, 'f3084c02f4bde02a7a0c66011559a73da6d0b32d4826b3372771a5fe723a4c9e'),
    ):
        names.append(f'point-sets-{tag}.json')
        raw = (RESULTS/names[-1]).read_bytes()
        report = json.loads(raw)
        hashes = report['sha256']
        if (hashlib.sha256(raw).hexdigest() != digest or report['reference'] != reference or
                report['totals']['count'] != count or hashes['native_fit'] != hashes['smlib_fit'] or
                hashes['native_stroke'] != hashes['rust_stroke']):
            raise ValueError('point set comparison drift')
    return {'FitPointSet': ('reviewed-branch', 'bit-equal-samples', ', '.join(names))}


def check_projection_batches(reference):
    names = []
    for tag, count, digest in (
        ('base', 2048, '591304efb6ddf961626d2eb1339e74fb69f09ed03b7eac514db0fe97ba9562c8'),
        ('stress', 100000, 'baf776a6eb5fa13334322c0707a5f8a03b5f45232ba1240bee511407194a053c'),
    ):
        names.append(f'closest-{tag}.json')
        raw = (RESULTS/names[-1]).read_bytes()
        report = json.loads(raw)
        hashes = report['projection_sha256']
        stats = report['totals']
        if (hashlib.sha256(raw).hexdigest() != digest or report['reference'] != reference or
                report['count'] != count or stats['requests'] != 8*count or
                stats.get('nvidia_composed_diff') or hashes['native'] != hashes['smlib'] or
                report['max_plane_error'] > 1.e-12 or stats.get('label_errors')):
            raise ValueError('bounded tensor projection drift')
    return {'FaceProjection::Closest(batch)': ('composed', 'bit-equal-samples', ', '.join(names))}


def check_planes(reference):
    names, charts = [], []
    for tag, count, direct_digest, chart_digest in (
        ('base', 4096, '9b49c84630275e22c44b74a846f970895e9c2c5b4f450cb58acb96e2e81da3f9',
         'a20612ce79d952d8685ce6d742b9fae2387a38f600e6efd60c6e6d5e6498e5bb'),
        ('stress', 100000, 'e2653ce04eca86f9f11091be3c5dfd8d715cc170a801fc2bfb592cc2ebadaa0f',
         'adc52e6b52f1fba843715487a456cf51c13cd924628fdcf2fdb5ade36f54edff'),
    ):
        names.append(f'smlib-planes-{tag}.json')
        charts.append(f'plane-charts-{tag}.json')
        raw = (RESULTS/names[-1]).read_bytes()
        result = json.loads(raw)
        if (hashlib.sha256(raw).hexdigest() != direct_digest or result['reference'] != reference or
                result['count'] != count or result['totals']['differences'] or
                result['sha256']['native'] != result['sha256']['smlib']):
            raise ValueError('plane recognition or planarity drift')
        raw = (RESULTS/charts[-1]).read_bytes()
        chart = json.loads(raw)
        if (hashlib.sha256(raw).hexdigest() != chart_digest or chart['reference'] != reference or
                chart['sha256']['input'] != result['sha256']['input'] or
                chart['sha256']['native'] != chart['sha256']['composed'] or
                chart['totals']['composed'] or chart['totals']['patches'] != count):
            raise ValueError('midpoint chart drift')
    raw = (RESULTS/'bilinear.json').read_bytes()
    points = json.loads(raw)
    if (hashlib.sha256(raw).hexdigest() !=
            'ebcf3c629f4ca72245fc542972d0a1a4408efc4ae0115a4a1396b70f927e5446' or
            points['reference'] != reference or points['points'] != 1600000 or
            points['sha256']['native'] != points['sha256']['smlib']):
        raise ValueError('bilinear point drift')
    direct = ('reviewed-branch', 'bit-equal-samples', ', '.join(names))
    return {'Detail::TensorEvaluator::Position(net)': ('reviewed-branch', 'bit-equal-samples', 'bilinear.json'),
            'RecognizePlane': direct, 'SurfacePlanarity': direct,
            'PlanarTensor': ('composed', 'bit-equal-samples', ', '.join(charts))}


def check_edges(reference):
    records = (
        ('base', 4096, '8fac5f3ecfff7b9fb153b5ee73e1a65d9410c94925d48d2c614bd6ec24679b6c'),
        ('stress', 100000, 'eb4e1f1175023aebb95173582d71bb410f5ecfb400284d02cd592cca7fbf2f17'),
    )
    evidence = []
    for tag, count, digest in records:
        name = f'smlib-edges-{tag}.json'
        raw = (RESULTS/name).read_bytes()
        result = json.loads(raw)
        if (result['reference'] != reference or result['count'] != count or
                result['totals']['points'] != 7 * count or len(result['groups']) != 16 or
                result['differences'] or result['sha256']['native'] != result['sha256']['smlib'] or
                hashlib.sha256(raw).hexdigest() != digest):
            raise ValueError('edge circle or tangent drift')
        evidence.append(name)
    return {'RecognizeCircle': ('reviewed-branch', 'bit-equal-samples', ', '.join(evidence)),
            'EdgeTangent': ('composed', 'bit-equal-samples', ', '.join(evidence))}


def check_topology(reference):
    """Pin both classifications and all numbered uses, including invalid references."""
    for tag, digest in (
            ('base', 'a4fa4a50a1a8da4d1f8306bc2c7bace4df442c4bf1f459f17a618b271bd41b99'),
            ('stress', '875921d89f7f24842f7e652862802bd837cbf0184809959a33ee9cf348019822')):
        raw = (RESULTS/f'topology-{tag}.json').read_bytes()
        result = json.loads(raw)
        if (hashlib.sha256(raw).hexdigest() != digest or
                result['reference_sha256'] != result['native_sha256']):
            raise ValueError('canonical numbering drift')
    grid = json.loads((RESULTS/'topology-grid.json').read_bytes())
    if (grid['side'] != 320 or grid['faces'] != 102400 or grid['uses'] != 409600 or
            grid['input_sha256'] != '7079817ae92b8ccc76c7bf0a5f6464dac071e0a963e79a1e20ba3c830e9fd232' or
            grid['expected_sha256'] != '5cb20db1d4c62f0bf34eba307128090dd8bbb3a922c81e0920e01433238fb47e' or
            grid['connectivity']['sha256'] != grid['expected_sha256']):
        raise ValueError('periodic topology drift')
    for key in ('native','reference'):
        samples = grid[key]['samples']
        if len(samples) != 5 or any(s['sha256'] !=
                '9815b0fd0cf84aeb2a65b78fc7e5729697a39a82b79ca2f6946db815e9a03665' for s in samples):
            raise ValueError('large shell numbering drift')
    name = 'smlib-topology.json'
    raw = (RESULTS/name).read_bytes()
    result = json.loads(raw)
    if (result['reference'] != reference or result['rust_sha256'] != result['native_sha256'] or
            result['oracle_sha256'] != result['answers_sha256'] or hashlib.sha256(raw).hexdigest() !=
            'c1ca694237cca4db25f89fd1916e662f2ed5f2e9282d4b3f9a07dcaaf79b0b6d'):
        raise ValueError('primitive topology drift')
    separated = 'smlib-separation.json'
    raw = (RESULTS/separated).read_bytes()
    split = json.loads(raw)
    if (split['reference'] != reference or split['cases'] != 240 or
            split['native_sha256'] != split['reference_sha256'] or
            hashlib.sha256(raw).hexdigest() !=
            '9ccdbdbbbfc1d8a07880f989610b207ff4f063238c99839dca1316b73cdf97c2'):
        raise ValueError('nested shell separation drift')
    return {'Topology::SeparateBodies': ('reviewed-branch', 'bit-equal-samples', separated),
            'Topology::IsSheet': ('reviewed-branch', 'bit-equal-samples', name),
            'Topology::FaceNeighbours': ('partial', 'bit-equal-samples', name)}


def check_profile(reference):
    """Pin complete records, independent geometric diagnostics and the separate Rust comparison."""
    reports = {
        'properties-base': 'c0013ae8f5389cd06854cb21fd86bd69539aa6d895182a7d1b3f2568d760c6e8',
        'properties-holdout': '4e0e6ddf297744af3c6ca8c08b6048013419a394c630878002d4404d81d3dddb',
        'cubic-base': '69da10043053337c9e9ac62cfefd5344e25cf970abde100f0c0dc6371899764f',
        'cubic-holdout': '73fb8c0b82ed70ab0bf4c8b11095deade27fb0d6fdbea631bb8a640fbdbcbc27',
        'cubic-stress': 'a3ead061595dc449d1d7565212df2b5588ef9645df2bdacc3f7328b8ce5defe7',
    }
    properties, cubics = [], []
    for key, expected in reports.items():
        name = f'smlib-{key}.json'
        raw = (RESULTS/name).read_bytes()
        data = json.loads(raw)
        cubic = key.startswith('cubic')
        oracle = data['smlib_sha256' if cubic else 'reference_sha256']
        if (data['reference'] != reference or oracle != data['native_sha256'] or
                hashlib.sha256(raw).hexdigest() != expected):
            raise ValueError(f'changed cubic or local solver evidence for {key}')
        (cubics if cubic else properties).append(name)
    result = {method: ('reviewed-branch', 'bit-equal-samples', ' + '.join(properties))
              for method in ('LocalCurveMinimum', 'LocalCubicMinimum')}
    for method in ('CubicChordBound', 'ClassifyCubic', 'CubicPieces'):
        result[method] = ('reviewed-branch', 'bit-equal-samples', ' + '.join(cubics))
    return result


def check_reversal(reference):
    """Pin both reference variants and all kernel streams, including rejected edits."""
    names = []
    total = Counter()
    for tag, seed, count, digest in (
            ('base', 73231, 2048, '0244929790cff4aa4cde74a6f85c66c3984a36da79eb243ab7a94e2b2bb14f4c'),
            ('holdout', 61981, 8192, 'e2b736968b941774c771622aae5ecf319491f2783ce54ef2f364bdc031825bd6'),
            ('stress', 5717, 4096, '10c15f0b95b3e5f8ae4a28ccd28fd76175c4c308a5bf00c7d5dc09a99ca1ea58'),
            ('large', 73231, 4, '70548e7e7897b336227c0f05ee3fb33b9ec930ca4b8deb9ca41d8993c5be6e88')):
        names.append(f'smlib-reversal-{tag}.json')
        report = json.loads((RESULTS/names[-1]).read_text())
        pinned = {key: value for key, value in report.items() if key.endswith('sha256') or key == 'groups'}
        oracle = report['reference_sha256']
        if (report['reference'] != reference or report['seed'] != seed or report['count'] != count or
                report['stress'] != (tag == 'stress') or report['large'] != (tag == 'large') or
                oracle != report['raw_sha256'] or oracle != report['in_place_sha256'] or
                not 0. <= report['worst'] <= 1.e-10 or
                hashlib.sha256(json.dumps(pinned, sort_keys=True).encode()).hexdigest() != digest):
            raise ValueError(f'changed tensor reversal evidence for {tag}')
        total.update(sum(map(Counter, report['groups'].values()), Counter()))
    if total != Counter(calls=28680, controls=9036658, samples=69144, invalid_basis=2048,
                        merged=512, end_support=3072, accepted=23048):
        raise ValueError('changed tensor reversal coverage')
    files = ' + '.join(names)
    return {'Surface::ReversedData': ('reviewed-branch', 'bit-equal-samples', files),
            'Surface::Reversed': ('reviewed-branch', 'different', files)}


def check_iso(reference):
    """Require both original control polygons and independent admission results."""
    names = ['smlib-iso.json', 'smlib-iso-large.json']
    for i, name in enumerate(names):
        check_sections(reference, json.loads((RESULTS / name).read_text()), i)
    return {'Surface::IsoCurve': ('reviewed-branch', 'bit-equal-samples', ' + '.join(names))}


def check_sections(reference, data, i):
    """Retain the six distinct axis and boundary groups in each run."""
    inputs = ('11dcfbb7acde0ab4bb7d5ca2a1e35381866a811f4c8aa1479510a9ec499f03f2',
              'd665a8b59f77dfae9f6ae6dadb25ae5f912a8ee546aff9ad80cfb29b960fcca4')
    raw = ('c9e186382ba19ec6616eb3023935d8e60405db33f1242c00467d441b7032c80a',
           '12902fd093af49d4a2cac2be3b3264800bcf8e668ee013c0a88103615247f68f')
    checked = ('22e41e309c62bbcdb94532cd77377652b75ad0ba974e18fd8667a79f68613f23',
               'bca7963f1d113fe4cb184dd88858fe97bbd90aadc124343816e81c8de291aa04')
    before = ('52758b6ca86932969716447c0f87a9f4e1167544b5cad31f90968bbd5edee277',
              '8306f2c05c55492b6d0b0d55fb507eed2f16e77d8869b380f93e747ede09bd83')
    if (data['reference'] != reference or data['seed'] != (18329, 67307)[i] or
            data['count'] != (2048, 8192)[i] or data['input_sha256'] != inputs[i] or
            data['reference_sha256'] != raw[i] or data['native_sha256'] != raw[i] or
            data['checked_sha256'] != checked[i]):
        raise ValueError('changed section sample or output')
    expected = (
        {'u_boundary': (3894, 68146), 'u_interior': (12288, 206447), 'u_unclamped': (202, 3476),
         'v_boundary': (3896, 68278), 'v_interior': (12288, 205040), 'v_unclamped': (200, 3482)},
        {'u_boundary': (15574, 271488), 'u_interior': (49152, 823413), 'u_unclamped': (810, 14050),
         'v_boundary': (15576, 271728), 'v_interior': (49152, 816398), 'v_unclamped': (808, 14058)})[i]
    if data['groups'].keys() != expected.keys() or data['worst'].keys() != expected.keys():
        raise ValueError('changed section groups')
    for key, (calls, controls) in expected.items():
        group = data['groups'][key]
        rejected = (512, 2048)[i] if key.endswith('_interior') else 0
        failed = calls if key.endswith('_unclamped') else 0
        if (group['calls'] != calls or group['controls'] != controls or group.get('rejected', 0) != rejected or
                group['accepted'] != calls - rejected - failed or group['shape_failed'] != failed or
                (data['worst'][key] > 1.e-10) != bool(failed)):
            raise ValueError('changed section acceptance or error')
    if 'before_sha256' in data:
        total = sum(map(Counter, data['groups'].values()), Counter())
        if (data['before_sha256'] != before[i] or
                total['old_different'] != (22267, 89346)[i] or total['old_status'] != (1024, 4096)[i]):
            raise ValueError('changed historical section comparison')


def check_tensor_reduction(reference):
    """Keep identical records and geometric failures independently reproducible."""
    files = {'once': [], 'alternating': []}
    passed = dict.fromkeys(files, True)
    for key, expected, source, output, checked in (
            ('modeling', (12288, 179019, 5834, 2501, 257, 224, 33, 2, 5684, 3183, 679),
             '32149914f57e004f6a6d4e7cc11d736f58045d41132366fb267458a1fceb0831',
             'a57e6b5848350ae1abef2bb8ec4317114078401718e407ace0ab8b4b124d2e97',
             'a7750c99a64d1625b6b2b85d07570c7fde2671da0f87c3029afe53c5ae448d41'),
            ('general', (4608, 68808, 2160, 938, 183, 177, 6, 0, 2060, 1122, 282),
             '15ce7f3a60bcc54ac253a6532e89b405308a6cbf1eec0f7e9eb14348e163ccf6',
             '86cd89a2e3922697d0498dfa3f3b320d0a208bd417149c321b9ccf1d26dd0e57',
             'd29f285cbe0d55372f7eaf18a7c6c4dd71cc8df1f58366771c958de796f8acaf'),
            ('holdout', (4608, 65047, 2152, 945, 181, 177, 4, 0, 2076, 1131, 294),
             'f6222d0c6f48b180a10505660743a7911af3314cad99e990d59d5769baad8a6e',
             '4462d5d097bfd95b8190afe4f3778d081363b4a807ee0d25e6440dd293b1b0f3',
             'bd23e646e33f1db80b490ea229fbdbf14cb747a88481dc13c9ad5c96b78f33a4'),
            ('extended', (73728, 1046790, 34982, 14966, 1668, 1492, 176, 32, 34179, 19213, 4119),
             '02194f733c3f04f3c12586ea56b3636a182caf38011c61355468d773fe53658f',
             '8164524421f41caba13a8b79c7a2cf7028ef52987336bf8621708cbb6133baba',
             '70272a8d549d142240a57b1b11dd866af4dd95479409211ac1bf77f0da904e45'),
            ('stress', (3072, 51759, 1674, 759, 67, 36, 31, 0, 1267, 508, 102),
             'dc3c449470e5588b62aabaad35ccc1aac61b83597dc518eb79271fab773af8c6',
             '8b9f72acbff1a19c22bbddb4d05cade85b4593f2b711a25237acc2892ab4b66f',
             '3efb2c2c7fc412ccdc2429a44abf594bf0ac245cc2776dcca88969b7e1afbb32'),
            ('edges', (12288, 73728, 4096, 0, 0, 0, 0, 0, 0, 0, 0),
             '19bde9fca582c298df90bd686959da20a7ee0dd0403baca4cee32f60b497e962',
             '67fef15dd575c438f41dcdcb7da142cb37da39164db16d0a4f54253798388bf0',
             '3381de4ca9f3a477f25989dfc8b744e7916046b7aa369f61a9a2f7dc0963ec9e')):
        name = f'smlib-tensor-reduction-{key}.json'
        record = json.loads((RESULTS/name).read_text())
        groups = {'once_u', 'once_v'}
        if key != 'edges':
            groups.add('alternating')
            files['alternating'].append(name)
        files['once'].append(name)
        totals = Counter()
        for group, stats in record['groups'].items():
            totals.update(stats)
            passed[group.split('_')[0]] &= not stats.get('different')
            if stats['calls'] * len(groups) != 3 * record['count']:
                raise ValueError(f'incomplete tensor reduction group {group}')
        observed = tuple(totals[k] for k in ('calls', 'samples', 'rejected', 'unchanged',
                         'shape_failed', 'nonpositive', 'over_budget', 'zero_budget_miss',
                         'certified', 'certified_changes', 'both'))
        if (record['reference'] != reference or set(record['groups']) != groups or
                observed != expected or record['input_sha256'] != source or
                record['reference_sha256'] != output or record['checked_sha256'] != checked or
                totals['unexpected_status'] or totals['wrong_boundary_error'] or totals['singular'] or
                bool(totals['different']) != (record['native_sha256'] != output)):
            raise ValueError(f'changed tensor reduction evidence in {name}')
    return {method: ('reviewed-branch', 'bit-equal-samples' if passed[key] else 'different',
                     ' + '.join(files[key]))
            for key, method in [('once', 'Surface::ReduceDegreeOnce'),
                                ('alternating', 'Surface::ReduceDegree')]}


def check_skin_refinement():
    """Verify native controls and independent displacement samples in every row family."""
    file = HERE / 'skin-refine.csv'
    with file.open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    families = {(int(r['degree']), int(r['rational'])) for r in rows}
    if (len(rows) != 10 or families != {(d, w) for d in range(1, 6) for w in (0, 1)} or
            any(int(r['calls']) != 10000 or int(r['different']) or int(r['points']) != 170000
                or not 0 <= float(r['peak']) <= 1.e-12 for r in rows) or
            sum(int(r['fields']) for r in rows) != 8801688 or
            hashlib.sha256(file.read_bytes()).hexdigest() !=
            'a201ca9c2fc2a56d415ce89654f5d9b4ad30f19ba111f7ec9e0dede558f1d87b'):
        raise ValueError('Changed skin row refinement evidence')
    return 'reviewed-branch', 'bit-equal-samples', '../../skin-refine.csv'


def check_protected_knots():
    """Require all three families, all three directions and the original field counts."""
    file = HERE / 'protected-knots.csv'
    with file.open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    expected = {(family, axis) for family in ('rail', 'polynomial', 'rational')
                for axis in ('U', 'V', 'UV')}
    failures = ('native_failures', 'local_failures', 'status_differences', 'shape_differences',
                'changed_fields', 'mismatches', 'over_budget')
    if (len(rows) != len(expected) or {(r['family'], r['axis']) for r in rows} != expected or
            any(int(r['calls']) != 4096 or not int(r['changed']) or not int(r['protected_repeats'])
                or any(int(r[k]) for k in failures) for r in rows) or
            sum(int(r['fields']) for r in rows) != 41520987 or
            sum(int(r['samples']) for r in rows) != 4089095 or
            hashlib.sha256(file.read_bytes()).hexdigest() !=
            '54f76cc5e7835f61f92b31bf8d252ec1cfc8498afc64ac30d637ebd2c96496e3'):
        raise ValueError('Changed protected knot removal evidence')
    return 'reviewed-branch', 'bit-equal-samples', '../../protected-knots.csv'


def check_tensor_removal(reference):
    """Pin complete tensor records and report cases where the reference did not terminate."""
    methods = {'error': 'Surface::KnotRemovalError', 'single': 'Surface::RemoveKnot',
               'global': 'Surface::RemoveKnots'}
    files = {key: [] for key in methods}
    passed = dict.fromkeys(methods, True)
    for key, expected, source, output, checked in (
            ('modeling', (28672, 343513, 362, 10, 63, 126, 19524, 5655, 831),
             'c0305ddd6c92aaab7eedcda07b767bf355bb6f7191325dfc2ad5d976cb862902',
             '309d4cd37fe596943b29fe6483f3c137e938ce2842797f72862e05a3447d9da0',
             'b286c00e763837f77e3aa17625f79d3d190fab32d37c123e847fe25c118255a1'),
            ('extended', (57344, 666670, 705, 5, 147, 262, 39140, 11177, 1652),
             '6e01fa55ef748121b2b87139740b90187209b15838eefdcf5bb7d29fa04bf4fb',
             '0335736d47257f7bd872fe5f952303d9175f4b64483872d8a1cd552467d2a1d2',
             'e957ad12005655d7b18375e07c94a6a327a1d05ad4955239f9ea1e71067a9193'),
            ('general', (10752, 118515, 132, 0, 31, 54, 7324, 1953, 282),
             'b10f60e0a124986bb47bb35206adb942ea303af696a9693fade43e7d7a5f70a9',
             'b916e9900ee7a098003a2cd09cdcb2f7ca023511b53c1854a885538757270699',
             'e5d847540ce133ab6895eb8ada2f26b1775fb0068cffc592322beba8f989e6e8'),
            ('holdout', (7168, 74988, 88, 0, 19, 30, 4892, 1272, 179),
             '44aacf7dcf2b608372c19afb054c9961dae0c72fd01dc3e70334fdced7325f00',
             'da8f51826a812a02dc073e45413954adba1696f393daca9ded3ec98f7c374e78',
             '288131ab624844ec3d65aced9b4d87a894da5181005fb4671afbd878d2e69c28'),
            ('partial', (1024, 15360, 0, 0, 0, 1024, 0, 0, 0),
             '42f7ef7c46a11735917bb9f14ce078d7ec45297031d17ff9fa790dee7f3270bf',
             'cf857f93cffe1f4f022d6de90694d785fd9ba2292ec0d74171c20cd1bf6e03aa',
             '20c9785a5be84a0eecf5d6b76f928a1ccf9539ed5314e32fe074bf027f554853'),
            ('stress', (1778, 34830, 60, 36, 5, 7, 1173, 397, 72),
             '14161a3409a6317912c6a418bb393cf5a0e0c9ebe340cb1794d1178caeafb853',
             '5961d5ebdc7005c827e66cc228874ea6827e7afbdf773bafde275ab59ad1bad2',
             '32f9b1a3da9426727a50b9ea424b3253d55deb5c50c98c8fa1608d875a9be080')):
        name = f'smlib-tensor-removal-{key}.json'
        record = json.loads((RESULTS/name).read_text())
        kinds = {'single'} if key == 'partial' else set(methods)
        expected_groups = {kind+'_'+axis for kind in kinds for axis in ('u', 'v')}
        if key != 'partial':
            expected_groups.add('global_uv')
        totals = Counter()
        for group, stats in record['groups'].items():
            totals.update(stats)
            kind = group.split('_')[0]
            passed[kind] &= not stats.get('different')
            count = record['count']//2 if key == 'partial' else record['count']
            if stats['calls'] + stats.get('reference_timeout', 0) != count:
                raise ValueError(f'incomplete tensor removal group {group}')
        for kind in kinds:
            files[kind].append(name)
        if key == 'stress':
            digest = hashlib.sha256(json.dumps(record['timeouts'], sort_keys=True).encode()).hexdigest()
            if digest != '38cf1f2fed93fc1c5191c7d4e619a018e208c18274ce98c1fc465856dfd2c341' or record['groups']['global_uv']['reference_timeout'] != 14:
                raise ValueError('changed tensor timeout evidence')
        elif record['timeouts']:
            raise ValueError('unexpected reference timeout')
        observed = tuple(totals[k] for k in ('calls', 'samples', 'rejected', 'unexpected_status',
                         'over_budget', 'partial_write', 'certified', 'certified_changes', 'both'))
        if (record['reference'] != reference or set(record['groups']) != expected_groups or
                observed != expected or record['input_sha256'] != source or
                record['reference_sha256'] != output or record['checked_sha256'] != checked or
                bool(totals['different']) != (record['native_sha256'] != output)):
            raise ValueError(f'changed tensor removal evidence in {name}')
    return {method: ('reviewed-branch', 'bit-equal-samples' if passed[key] else 'different',
                     ' + '.join(files[key])) for key, method in methods.items()}


def check_extrema(reference):
    """Check all bases, independent of the subset chosen by each editing operation."""
    files = []
    totals = Counter()
    for key, expected, source, output in (
            ('general', (4096, 129417, 1536392, 0),
             'ffdc21ef3a2acd6c22859b7702a4149db7f9a7e3f8e5eb2c4373c84319533635',
             'da794f9a244aec3c2c6f954a61ad9267b13c11080c67cd56a6e118a68f1a993b'),
            ('holdout', (4096, 127567, 1515575, 3),
             'c9e24abcaf52ee76a612795a3dd4bba4c110e51da73b951dc35f5a8cd5f8046a',
             'ec312d13d9f2c6d0b1887deae8e75804c4c7ff74a4f8ef9d6c02722ea56303a0'),
            ('stress', (4096, 106141, 1259152, 11893),
             'c71f09ca27339371cd48ad227d361c43e5acc54142f2f0bb2bbbcc6537428479',
             '8f14d69fd875f66d1de78cec6325c4e79d2d43f6ce606a889f193e762506ff75'),
            ('modeling', (4096, 50151, 227505, 0),
             'c2fc9789c573329fa64af034fbf4688ea5b9681b7436fd61dd6dca17b63a8aff',
             '9aa88cb9087cf325582d18d28fdfd0d2d4362fa9fcc085ae253336f3e81c5ce8')):
        name = f'smlib-extrema-{key}.json'
        record = json.loads((RESULTS/name).read_text())
        stats = Counter(record['stats'])
        observed = tuple(stats[k] for k in ('vectors', 'bases', 'spans', 'fallback'))
        if (record['reference'] != reference or record['input_sha256'] != source or
                record['reference_sha256'] != output or observed != expected or
                bool(stats['different_peak'] + stats['different_spans']) != (record['native_sha256'] != output)):
            raise ValueError(f'changed extrema evidence in {name}')
        totals.update(stats)
        files.append(name)
    return {method: ('reviewed-branch', 'different' if totals[key] else 'bit-equal-samples',
                     ' + '.join(files))
            for method, key in (('Detail::BasisMaximum', 'different_peak'),
                                ('Detail::FindBasisExtrema', 'different_spans'))}


def check_joint_sweep(reference):
    """Check the current sweep, previous implementation and independent shape checks."""
    name = 'smlib-joint-sweep.json'
    report = json.loads((RESULTS/name).read_text())
    records = {key: {k: v for k, v in row.items() if k not in ('milliseconds', 'median_ms')}
               for key, row in report.items() if isinstance(row, dict)}
    if (report['reference'] != reference or report['seed'] != 952781 or
            hashlib.sha256(json.dumps(records, sort_keys=True).encode()).hexdigest() !=
            '40d30a16f86876cca6b70cc3aa852d050f4494feaa0b0ae2f5818af4cb990e14'):
        raise ValueError('changed joint sweep evidence')
    for key, row in records.items():
        raw = row['output_sha256']
        checked = row['checked_sha256']
        if (len(set(raw.values())) != 1 or len(set(checked.values())) != 1 or
                row['checks']['guard_over_budget'] or
                (key.isdigit() and row['checks']['sample_over_budget'])):
            raise ValueError(f'joint sweep regression in {key}')
        if key in ('regular', 'irregular'):
            baseline = json.loads((RESULTS/f'smlib-knots-{key}.json').read_text())
            if (row['input_sha256'] != baseline['input_sha256'] or
                    raw['reference'] != baseline['reference_sha256'] or
                    checked['native'] != baseline['checked_sha256']):
                raise ValueError(f'inconsistent joint baseline in {key}')
    return name


def check_knots(reference):
    """Keep reference comparisons separate from geometry and derivative checks."""
    methods = {'error': 'KnotRemovalError', 'single': 'RemoveKnot', 'global': 'RemoveKnots',
               'constrained': 'RemoveKnotsConstrained', 'joints': 'RemoveSmoothJoints'}
    files = {key: [] for key in methods}
    passed = dict.fromkeys(methods, True)
    guarded = 0
    for key, expected, source, output, checked in (
            ('general', (16384, 79857, 266, 0, 2, 41, 48, 11239, 2678),
             'e18a8f1e6ebb37d4b1479324bfecd77ef763781b22b983b33e8f62ea71d00b6b',
             'a2779681713d54182091602741d5f58ac11e8df2c52c6758bcb60a62eb28f79a',
             'f22b0696c951c67cc462b1db89e1d82014d64ddf44a5776d96ce5f21bae9419d'),
            ('holdout', (16384, 75510, 268, 2, 2, 30, 33, 11319, 2563),
             '305aea74207b57b5905c25ab57075ee9b9e76e5ef8804b3cdcee49d30184e0aa',
             'aeb7631c5da40bb0d31e7f19ad45e01f521638ac237a0db8a6a7c41d71a46dba',
             '7af4377a2a2b6c64255c4dd91ccfeb8ebe16b0ec4b31671beabf2915b3cd5312'),
            ('stress', (16384, 51282, 901, 635, 1, 23, 34, 11050, 2598),
             '4fda5b3bfba42a68d9b17a35f9e99508f52821ec798233ce6be39f02fcca7de5',
             '9ed89e0e3c112b40db0c91f113b2382fd0f17684e8b38e3dc24bb6c3d6444d5c',
             '47e70b0186c7400ab454795a1402fa23bf39242a7ffba788b47ec11b46a7d6a5'),
            ('modeling', (16384, 82938, 266, 0, 1, 98, 118, 11281, 2824),
             'd92dc8a24b2186c0cbee48f45551527310bbb06db41769212d2d1e8964bc5860',
             'ccd00eba936b505c410f7037e2506ef491fae610efdfcf225879a4fa2d6761a0',
             '671ceab82daff115b3225e9ee5e1c6659f7ca5c49329e62e06d6204155eda077'),
            ('edges', (36864, 229376, 0, 0, 0, 0, 0, 12288, 0),
             'a4aed7f4cb2d54b3454edd7923c28de998d41070ed815467a003ac22366946bd',
             '443a6568f639027baef10cc0dfd56b0fe583400726843fa81c2ce8bfd69fce7d',
             '01b6e140945cb9cdc652bd3bc4fc42ed6da5dfe516d0d19418bc0059c4d52547'),
            ('regular', (8192, 44677, 0, 0, 34, 0, 0, 8151, 3136),
             '5cdb520f9516c4518edd9108a21125ce4d43e3d7f4738697acdd40870c7cbf50',
             '40b62b893bc5e9c5aa35b478f36feb212474867a86563aa47dfe22a15808c788',
             'b90771ad0dcfaa37ac451a734115f19cb74caad23b1253d9a8698e93ce7a29ab'),
            ('irregular', (8192, 37125, 0, 0, 30, 0, 0, 8158, 2631),
             'f6f83c9ca3a0f33c65d20487598e112e0bf388fc0cef9e9854a4e110df039a85',
             '917137a6a12c0c7660b7006ba8f5990525c5bd9755f1921b8a5f58d156167c3b',
             '24bf80670f3e68d86d6b04e679c4d9a604aac08123bbe7e4e1c60f022ff27c32')):
        name = f'smlib-knots-{key}.json'
        record = json.loads((RESULTS/name).read_text())
        groups = record['groups']
        kinds = set(methods) - {'joints'}
        if key == 'edges':
            kinds.remove('error')
        if key in ('regular', 'irregular'):
            kinds = {'joints'}
            guard = record['guarded_joints']
            old = json.loads((RESULTS/f'smlib-knots-old-{key}.json').read_text())
            if (old['reference'] != reference or old['input_sha256'] != source or
                    old['reference_sha256'] != output or old['native_sha256'] != guard['output_sha256'] or
                    guard['calls'] != expected[0] or guard.get('over_budget') or
                    guard.get('different', 0) != (78 if key == 'regular' else 80)):
                raise ValueError(f'changed joint guard evidence in {name}')
            guarded += guard.get('different', 0)
        totals = Counter()
        for kind, stats in groups.items():
            totals.update(stats)
            files[kind].append(name)
            passed[kind] &= not stats.get('different') and stats['calls'] == expected[0]//len(kinds)
        observed = tuple(totals[k] for k in ('calls', 'samples', 'rejected', 'unexpected_status',
                         'shape_failed', 'constraint_failed', 'tangent_failed', 'certified',
                         'certified_changes'))
        if (record['reference'] != reference or set(groups) != kinds or observed != expected or
                record['input_sha256'] != source or record['reference_sha256'] != output or
                record['checked_sha256'] != checked or totals['threshold_failed'] or
                bool(totals['different']) != (record['native_sha256'] != output)):
            raise ValueError(f'changed knot evidence in {name}')
    files['joints'].append(check_joint_sweep(reference))
    result = {method: ('composed' if key == 'joints' else 'reviewed-branch',
                       'bit-equal-samples' if passed[key] else 'different', ' + '.join(files[key]))
              for key, method in methods.items()}
    result['WithoutSmoothJoints'] = ('guarded', 'different' if guarded else 'bit-equal-samples',
                                     ' + '.join(files['joints']))
    return result


def check_spans(reference):
    """Pin end-span selection, tensor values and the exact set of failed nets."""
    passed = {mode: True for mode in ('spans', 'point', 'first', 'grid-first', 'scalar', 'grid', 'partials')}
    for name, count, failed, outside, source, expected in (
            ('smlib-spans.json', 512, [256], 6682,
             '1e948113f73d6d808b063cd40b3b12b6c5a144545d3e6a1b402d69b75c33d1a2',
             '98eb4f8e93de0847696be1d3a3b799cb091814db1b3b74ed6b9d6e2289695eef'),
            ('smlib-spans-holdout.json', 1024, [16, 256, 496, 526, 736, 776], 12163,
             'be08a00ef7925382ae0fc0f47d0ec5342bc49e627764beda0e9c34a3e1bc6e16',
             '8c8446017f6b8ae83def14292f19ec7737f6c8df86b618fa8cbfae0b46a6ef25')):
        record = json.loads((RESULTS/name).read_text())
        groups = record['groups']
        hashes = {key: row['reference_sha256'] for key, row in groups.items()}
        digest = hashlib.sha256(json.dumps(hashes, sort_keys=True).encode()).hexdigest()
        drift = record['reference_position_drift']
        if (record['reference'] != reference or record['input_sha256'] != source or
                record['count'] != count or digest != expected or set(groups) != set(passed) or
                drift['outside'] != outside or drift['checked'] != (count-len(failed))*100):
            raise ValueError(f'changed span evidence in {name}')
        for mode, row in groups.items():
            errors = [] if mode in ('point', 'spans') else failed
            records = count*40 if mode == 'spans' else (count-len(errors))*100
            if row['reference_failed'] != errors:
                raise ValueError(f'changed span failures in {name}')
            passed[mode] &= (row['records'] == records and row['failed'] == errors and
                             row['native_sha256'] == hashes[mode] and not row['different'])
    return passed


def check_division():
    """Check the two ordered slices including coordinates before grid normalization."""
    hashes = {
        'emit': '491333125d32cf483fbe5e0bcc10d83fad8f56df5bc7981ac5c35178b51793c1',
        'holdout': '8d29b5b883c5a7dfb7e391055db4020b3ecebd2c9a4e5b4cf919d028897c6ceb',
        'oblique': '2369bd52c68552a07b1600dcd7e6db2a42003bc9549af9113dc054f86ed32287',
        'diagonal': '2800ada65837ee136c0943ab88884cd46338d76a10341e5d8eff74be620676a6',
        'translated': 'fef0ed50034005c7ca7b7d1f25df03f458b926200dc16464e4f68623721eb082',
    }
    division = json.loads((RESULTS / 'division.json').read_text())
    suites = division['suites']
    if set(suites) != set(hashes) or not division['serial_parallel_bit_equal']:
        raise ValueError('unexpected division suites or threading difference')
    for key, count in (('boxes', 9216), ('halves', 18432), ('faces', 110603), ('edges', 221217)):
        if division[key] != count or sum(s[key] for s in suites.values()) != count:
            raise ValueError(f'unexpected division coverage for {key}')
    for mode, digest in hashes.items():
        suite = suites[mode]
        changed = suite['native_sha256'] != digest
        if (suite['reference_sha256'] != digest or suite['label_or_grid_mismatches'] or
                suite['boxes'] != (1024 if mode == 'emit' else 2048) or
                bool(suite['boxes_with_bit_differences']) != changed or
                bool(suite['differing_coordinate_occurrences']) != changed):
            raise ValueError(f'unexpected division results for {mode}')
    changed = sum(s['boxes_with_bit_differences'] for s in suites.values())
    if changed != division['boxes_with_bit_differences'] or division['label_or_grid_mismatches']:
        raise ValueError('inconsistent division totals')
    return ('partial', 'different' if changed else 'bit-equal-samples', 'division.json')


def check_levels():
    """Only three level queries have a direct SMLib reference on boxes."""
    name = 'levels.json'
    raw = (RESULTS / name).read_bytes()
    report = json.loads(raw)
    counts = report['counts']
    if (hashlib.sha256(raw).hexdigest() !=
            '80a4c0c5a872ebba3a3a301b15a2d9d063c812d65c30ef40824a87a8bf590761' or
            counts['native_boxes'] != 4096 or counts['bodies'] != 8192 or
            counts['exact_native_past_errors'] or counts['rust_past'] != 24 or
            not report['parallel'] or not report['sanitized'] or
            report['max_error']['geometry'] > 1.e-10):
        raise ValueError('changed directional measurement evidence')
    keys = {'LevelsAlong': 'smlib_levels', 'LevelsAlongDirection': 'smlib_direction',
            'ReachPast': 'smlib_reach'}
    return {'BodyQuery::' + method: ('partial', 'different' if counts.get(key) else
                                    'bit-equal-samples', name) for method, key in keys.items()}


def check_operations():
    """Keep the measured SMLib differences visible even when analytic checks pass."""
    previous = {
        'operations-before-contacts.json': 'e0d578e980ccb21e65611187bfd3c07ff5dccd17e5994affbb6c1e2fc6a079ae',
        'rim-profiles-before-contacts.json': '582d7c786fe4bc4c175c8a77944a5c15e98c8202cf52686043b533927a5ff5f8',
    }
    for name, digest in previous.items():
        if hashlib.sha256((RESULTS / name).read_bytes()).hexdigest() != digest:
            raise ValueError('changed analytic rim baseline')
    raw = (RESULTS / 'operations.json').read_bytes()
    report = json.loads(raw)
    mixed, sweep = report['mixed'], report['subsets']
    graph = sweep['chamfer_graph']
    if (hashlib.sha256(raw).hexdigest() !=
            '0fcfb1ff3d0bcc265a87e3d104190029e323fcf7e5f05d00d83fa3811ccadfd8' or
            mixed['smlib']['rim']['outside'] or mixed['analytic_rims']['low_level_max'] > 1.e-8 or
            any(mixed['analytic_rims'][k]['outside_1e_8'] != 100 for k in ('public', 'smlib')) or
            mixed['smlib_cases'] != 1600 or mixed['replays'] != 2 or sweep['replays'] != 2 or
            graph['cases'] != 4095 or graph['edges'] != 110580 or graph['vertices'] != 65528 or
            graph['max_coordinate_error'] > 1.e-8 or sweep['smlib']['chamfer']['outside']):
        raise ValueError('changed SMLib retained operation evidence')
    for name, totals in (('rim', (326, 552, 426)), ('torus', (337, 574, 437))):
        group = mixed['periodic'][name]
        if (group['cases'] != 100 or group['outside_1e-8'] or
                tuple(group[k] for k in ('vertices', 'edges', 'faces')) != totals or
                group['max_coordinate_error'] > 1.e-8):
            raise ValueError('changed SMLib periodic connectivity')
    raw = (RESULTS / 'rim-profiles.json').read_bytes()
    profiles = json.loads(raw)
    reference = profiles['smlib']
    if (hashlib.sha256(raw).hexdigest() !=
            '285495e75c5edaf3f3537b68166bc6bcba224bbd5f9b1108e0e4bbc591f56fb1' or
            profiles['paired']['points'] != 146286 or profiles['paired']['outside_1e_7'] or
            profiles['cases'] != 100 or profiles['replays'] != 2 or
            reference['points'] != 146286 or profiles['local']['points'] != reference['points'] or
            sum(net['faces'] for net in reference['surfaces']) != 126 or
            reference['outside_1e_7'] != 126 or profiles['local']['outside_1e_7'] != 126):
        raise ValueError('changed circular chamfer surface evidence')
    return {key: ('partial', 'different', 'operations.json') for key in (
        'HeldKernel::Boolean', 'HeldKernel::UnionAll', 'HeldKernel::Chamfer',
        'HeldKernel::Fillet', 'HeldKernel::FilletEach', 'HeldKernel::FilletChord',
        'Detail::Builder::Triple')}


def check_swept_sheets():
    """Preserve raw equality on simple chains and the separate geometric safety differences."""
    batches = (
        ('swept-sheet.json', 4608, 16495,
         '8eb2ae9fe80ce0f9dcfa2fb87a0436816cf734f8ae987fd3a3c36643b3d6e37d',
         '99cc9f8f03c55d25e22e730aa2b2820d80e823f0adf3d526295f1ffa41194353'),
        ('swept-sheet-stress.json', 100000, 358342,
         '872ba7c5189a2f368ad272553b2821d31ab16df9b8eb86e6bbed9184338b278c',
         '3507b05c5bf3b9cb996f18d2d4ba00175a466736da9fef68dc7dfa637e3b365a'),
    )
    families = ('open', 'closed', 'oblique', 'conic', 'cubic', 'mixed')
    for name, count, faces, inputs, output in batches:
        report = json.loads((RESULTS / name).read_bytes())
        groups = report['groups']
        if (report['count'] != count or report['modes'] != 2 or report['examples'] or
                report['input'] != inputs or report['reference'] != output or report['native'] != output or
                report['peaks'] != dict(poles=0., vertices=0.) or set(groups) != set(families) or
                sum(row['faces'] for row in groups.values()) != faces):
            raise ValueError(f'changed swept sheet evidence in {name}')
        for i, family in enumerate(families):
            n = count // len(families) + (i < count % len(families))
            row = groups[family]
            if row != dict(count=n, exact=n, topology=n, exact_poles=n, exact_vertices=n, faces=row['faces']):
                raise ValueError(f'changed {family} walls in {name}')

    name = 'swept-sheet-contacts.json'
    raw = (RESULTS / name).read_bytes()
    contacts = json.loads(raw)
    if (hashlib.sha256(raw).hexdigest() !=
            '17e2290012780884f5e804fbda68281db6a24b5a7acc92019c0570849d18b465' or
            contacts['circle']['pole_error'] != 8.881784197001252e-16):
        raise ValueError('changed periodic seam or self-contact evidence')
    for case in ('crossing', 'foldback', 'endpoint_on_edge', 'interior_crossing'):
        if contacts[case]['native'] != '0' or contacts[case]['incidence'][:2] != [1, 1]:
            raise ValueError(f'changed swept sheet safety decision for {case}')
    return {'HeldKernel::ExtrudeSheet': ('reviewed-branch', 'different', name)}


def check_paired_radii():
    """Keep failed SMLib measurements and timeouts distinct from local refusals."""
    name = "radii.json"
    raw = (RESULTS / name).read_bytes()
    if hashlib.sha256(raw).hexdigest() != "5c105550417b37692e5b7bd0f375ca9b69c219f58c9d0fc719c2897cf14ff783":
        raise ValueError("changed independent and adjacent fillet sample")
    record = json.loads(raw)
    groups = record["groups"]
    hashes = record["hashes"]
    local = {hashes[key] for key in ("serial", "tbb", "arrays", "arrays_tbb")}
    if (record["samples"] != 12000 or len(local) != 1 or
            any(sum(group.values()) != 2000 for group in groups.values()) or
            len(record["timeouts"]) != 62 or
            groups["two_distinct"] != dict(local_refused=2000) or
            groups["three_distinct"] != dict(local_refused=1921, smlib_mass_local_refused=17,
                                              smlib_timeout_local_refused=62) or
            groups["two_equal"]["metrics_differ"] != 1620 or
            groups["three_equal"]["metrics_differ"] != 1 or
            any(value > 1.e-9 for key, value in record["maxima"].items()
                if key.startswith("local_formula/"))):
        raise ValueError("changed paired radii status or analytic checks")
    retry = json.loads((RESULTS / "radii-retry.json").read_bytes())
    if (retry["source"] != hashlib.sha256(raw).hexdigest() or retry["seconds"] != 5 or
            retry["samples"] != 62 or retry["timeouts"] != 57 or
            [r["input"] for r in retry["answers"]] != [r["input"] for r in record["timeouts"]] or
            sum(r["output"] is None for r in retry["answers"]) != 57 or
            any(row["output"].split()[1:4] != ["14", "22", "10"]
                for row in retry["answers"] if row["output"] is not None)):
        raise ValueError("changed isolated fillet retries")
    topo = json.loads((RESULTS / "radii-topology.json").read_bytes())
    unresolved = {r["input"] for r in retry["answers"] if r["output"] is None}
    missed = {r["input"] for r in topo["exceptions"]}
    if (topo["samples"] != record["samples"] or
            any(hashes[k] != topo["hashes"][k] for k in ("inputs", "serial", "tbb")) or
            len(missed) != 56 or not missed.issubset(unresolved) or
            topo["groups"]["two_distinct"] != dict(v12_e18_f8_local_refused=2000) or
            topo["groups"]["three_distinct"] != dict(v14_e22_f10_local_refused=1551,
                                                      v13_e21_f10_local_refused=393, timeout=56)):
        raise ValueError("changed isolated SMLib fillet topology")
    san = json.loads((RESULTS / "radii-sanitizers.json").read_bytes())["fsan-matched.log"]
    if san["counts"] != dict(exact=8000, rejected=4000) or set(san["sha256"]) != local:
        raise ValueError("full sanitizer replay differs from release")
    previous = json.loads((RESULTS / "operations.json").read_bytes())
    for key in ("mixed", "subsets"):
        current = json.loads((RESULTS / f"corner-regression-{key}.json").read_bytes())
        if (current["local_hash"] != previous[key]["output_sha256"] or
                current["rows"] != previous[key]["count"] or
                current["smlib_cases"] != previous[key]["smlib_cases"]):
            raise ValueError("changed baseline edits after unifying radius selections")
    return {"HeldKernel::FilletRadii": ("partial", "different", name)}


def check_mitres():
    """Reject changed decisions, graph winding, raw splines or mass classifications."""
    name = "mitres.json"
    raw = (RESULTS / name).read_bytes()
    if hashlib.sha256(raw).hexdigest() != "ad62ed902441d08650dbb61c351450d9cea50ddccb8e28661d086b0dec3412b0":
        raise ValueError("changed two-radius corner evidence")
    data = json.loads(raw)
    counts = dict(directed_graph=2000, vertices_exact=14, vertices_close=1986,
                  curve_close=1747, curve_different=95, pole_count_different=158,
                  mass_close=226, mass_different=1774, all_measured_within_tolerance=187)
    regression = data["regression"]
    baseline = json.loads((RESULTS / "radii.json").read_bytes())
    variants = {"serial_pairs", "serial_arrays", "tbb_pairs", "tbb_arrays"}
    if (data["samples"] != 2000 or data["groups"] != counts or
            data["seed"] != baseline["seed"] or data["tolerance"] != 1.e-9 or
            regression["counts"] != dict(new=2000, unchanged=10000) or
            regression["previous_hash"] != baseline["hashes"]["serial"] or
            set(regression["hashes"]) != variants or len(set(regression["hashes"].values())) != 1 or
            len({data["hashes"][key] for key in variants}) != 1 or
            len(set(data["different_curve_ids"])) != 253 or
            data["maxima"]["vertex"] > 1.e-9 or not data["maxima"]["volume_rel"] > 1.e-9):
        raise ValueError("incomplete unequal-radius audit")
    previous = json.loads((RESULTS / "operations.json").read_bytes())
    for key in ("mixed", "subsets"):
        expected = dict(count=previous[key]["count"], digest=previous[key]["output_sha256"])
        if data["controls"][key] != expected:
            raise ValueError("operation controls changed")
    return {key: ("partial", "different", name)
            for key in ("HeldKernel::FilletRadii", "HeldKernel::FilletEach")}


def check_mitre_mass():
    """Verify the new face measurements independently of the first spatial-curve audit."""
    name = "mitre-mass.json"
    chart_name = "mitre-charts.json"
    raw = (RESULTS / name).read_bytes()
    charts = (RESULTS / chart_name).read_bytes()
    if (hashlib.sha256(raw).hexdigest() !=
            "6a2489149db010dacefe3d8296e094aa19934c4b883eca51d5e292ce1c1ff268" or
            hashlib.sha256(charts).hexdigest() !=
            "3acdb16b9c282957a1b6845fbe8cdb89cf2a2400ba585928b4a588e7091c72e5"):
        raise ValueError("changed mitre mass evidence")
    data, faces = json.loads(raw), json.loads(charts)
    previous = json.loads((RESULTS / "mitres.json").read_bytes())
    variants = {"serial_pairs", "serial_arrays", "tbb_pairs", "tbb_arrays"}
    regression = data["regression"]
    if (data["samples"] != 2000 or
            any(data[key] != previous[key] for key in
                ("seed", "tolerance", "different_curve_ids", "controls")) or
            any(data["hashes"][key] != previous["hashes"][key] for key in ("inputs", "smlib")) or
            len({data["hashes"][key] for key in variants}) != 1 or
            regression["counts"] != previous["regression"]["counts"] or
            regression["previous_hash"] != previous["regression"]["previous_hash"] or
            set(regression["hashes"]) != variants or len(set(regression["hashes"].values())) != 1 or
            data["groups"] != dict(previous["groups"], mass_close=1977, mass_different=23,
                                   all_measured_within_tolerance=1747) or
            len(set(data["different_mass_ids"])) != 23 or
            not set(data["different_mass_ids"]).issubset(data["different_curve_ids"]) or
            sum(data["knot_tail_lengths"].values()) != 253 or
            not data["maxima"]["area_rel"] <= 1.e-9 < data["maxima"]["volume_rel"]):
        raise ValueError("incomplete two-radius integrals")
    expected = dict(support_close=4000, knots_close=3500, uv_close=3500,
                    knots_count_different=314, uv_count_different=314,
                    knots_different=186, uv_different=186,
                    integrals_close=3416, integrals_different=584, all_close_or_exact=3135)
    if (faces["samples"] != data["samples"] or faces["faces"] != 4000 or
            faces["seed"] != data["seed"] or faces["tolerance"] != data["tolerance"] or
            faces["hashes"]["inputs"] != data["hashes"]["inputs"] or
            faces["hashes"]["serial"] != faces["hashes"]["tbb"] or faces["groups"] != expected or
            len(faces["failed"]) != 865 or len(faces["failed_integrals_by_column"]) != 26 or
            sum(faces["failed_integrals_by_column"]) != 3647):
        raise ValueError("incomplete cone or UV evidence")
    failed = {int(key.partition("/")[0]) for key in faces["failed"]}
    combined = failed.union(data["different_curve_ids"], data["different_mass_ids"])
    if data["samples"] - len(failed) != 1385 or data["samples"] - len(combined) != 1383:
        raise ValueError("changed combined face and body coverage")
    run = json.loads((RESULTS / "mitre-mass-checks.json").read_bytes())
    if (run["mass_changes"] != dict(fail_to_pass=1751, pass_to_pass=226, fail_to_fail=23) or
            run["before_sha256"] != previous["hashes"]["serial_pairs"] or
            run["input_sha256"] != data["hashes"]["inputs"] or
            run["unchanged_graph_and_spatial_splines"] != data["samples"] or
            run["asan_ubsan"]["run"] != "mitre ok 10000" or
            run["asan_ubsan"]["mitres_sha256"] != data["hashes"]["serial_pairs"] or
            run["rim_regression"]["samples"] != 1124 or
            run["rim_regression"]["before"] != run["rim_regression"]["after"]):
        raise ValueError("changed mitre regression or sanitizer evidence")
    for mode in ("serial", "tbb"):
        release = run["release"][mode]
        if (release["run"] != "mitre ok 10000" or
                release["leaks"] != "0 leaks for 0 total leaked bytes." or
                release["mitres_sha256"] != data["hashes"][mode+"_pairs"] or
                release["charts_sha256"] != faces["hashes"][mode]):
            raise ValueError(("changed mitre scheduler or leak evidence", mode))
    results = {key: ("partial", "different", name)
               for key in ("HeldKernel::FilletRadii", "HeldKernel::FilletEach")}
    results["Detail::FilletChart::Create"] = ("partial", "different", chart_name)
    return results


def check_mitre_trace():
    """Compare every changed ID with the previous spatial and two-face results."""
    name = "mitre-trace.json"
    chart_name = "mitre-trace-charts.json"
    for key, digest in (
        (name, "6f614b8b116588c49a2f36d7ebd26bcc8dc98384ecad699a3b2879e0646b517a"),
        (chart_name, "84072f7efb9637c4d5ec093ce7cf8ae3c7c107b0d946d1e940954451df44726e"),
        ("mitre-trace-checks.json", "c0a2ea774ba95588a9dea9e180d34d956bf678912e98b5b925a4bcedc47e641c"),
        ("mitre-orientations.json", "0261b1c8caf09149e682e39343b7f265fa8cbc26b05a854e4884fc38a07364af"),
    ):
        if hashlib.sha256((RESULTS / key).read_bytes()).hexdigest() != digest:
            raise ValueError(("changed mitre evidence", key))
    data = json.loads((RESULTS / name).read_bytes())
    faces = json.loads((RESULTS / chart_name).read_bytes())
    report = json.loads((RESULTS / "mitre-trace-checks.json").read_bytes())
    previous = json.loads((RESULTS / "mitre-mass.json").read_bytes())
    previous_faces = json.loads((RESULTS / "mitre-charts.json").read_bytes())
    if (data["samples"] != 2000 or faces["faces"] != 4000 or
            any(current[k] != old[k] for current, old in ((data, previous), (faces, previous_faces))
                for k in ("samples", "seed", "tolerance")) or
            any(current["hashes"][k] != old["hashes"][k]
                for current, old in ((data, previous), (faces, previous_faces))
                for k in ("inputs", "smlib"))):
        raise ValueError("changed two-radius corpus or SMLib result")
    variants = {"serial_pairs", "tbb_pairs", "serial_arrays", "tbb_arrays"}
    if (set(data["hashes"]) != variants | {"inputs", "smlib"} or
            len({data["hashes"][key] for key in variants}) != 1 or
            faces["hashes"]["serial"] != faces["hashes"]["tbb"] or
            data["controls"] != previous["controls"] or
            any(data["regression"][k] != previous["regression"][k]
                for k in ("counts", "previous_hash")) or
            set(data["regression"]["hashes"]) != variants or
            len(set(data["regression"]["hashes"].values())) != 1):
        raise ValueError("changed scheduler, API or unrelated corner")
    if (data["groups"] != dict(directed_graph=2000, vertices_exact=14, vertices_close=1986,
                               curve_close=1925, curve_different=34, pole_count_different=41,
                               mass_close=2000, all_measured_within_tolerance=1925) or
            data["different_mass_ids"] or len(set(data["different_curve_ids"])) != 75 or
            sum(data["knot_tail_lengths"].values()) != 75 or
            faces["groups"] != dict(support_close=4000, uv_close=3860, knots_close=3860,
                                    knots_count_different=82, uv_count_different=82,
                                    knots_different=58, uv_different=58, integrals_close=3561,
                                    integrals_different=439, all_close_or_exact=3464) or
            len(faces["failed"]) != 536 or len(faces["failed_integrals_by_column"]) != 26 or
            sum(faces["failed_integrals_by_column"]) != 1996):
        raise ValueError("changed two-radius curve or chart measurement")

    def failures(body, charts):
        curves = set(body["different_curve_ids"])
        mass = set(body["different_mass_ids"])
        panels = charts["failed"]
        return dict(curve=curves, mass=mass, charts=set(panels),
                    uv={i for i, fields in panels.items() if "uv" in fields},
                    integrals={i for i, fields in panels.items() if "integrals" in fields},
                    combined=curves | mass | {int(i.split("/")[0]) for i in panels})

    before, after = failures(previous, previous_faces), failures(data, faces)
    for field, old in before.items():
        new = after[field]
        if report["changes"][field] != dict(resolved=len(old-new), remaining=len(new & old),
                                            regressed=sorted(new-old)):
            raise ValueError(("incomplete two-radius regression list", field))
    if (len(after["combined"]) != 470 or
            report["previous_output"] != previous["hashes"]["serial_pairs"] or
            report["sanitized_output"] != data["hashes"]["serial_pairs"] or
            report["asan_ubsan"] != "mitre ok 10000"):
        raise ValueError("changed strict combined result or sanitizer output")
    for mode in ("serial", "tbb"):
        release = report["release"][mode]
        if (release["run"] != "mitre ok 10000" or
                release["leaks"] != "0 leaks for 0 total leaked bytes." or
                release["mitres_sha256"] != data["hashes"][mode+"_pairs"] or
                release["charts_sha256"] != faces["hashes"][mode]):
            raise ValueError(("changed two-radius build", mode))
    orient = json.loads((RESULTS / "mitre-orientations.json").read_bytes())
    cases = set(report["changes"]["curve"]["regressed"])
    missed = orient["different_curve_ids"]
    if (orient["samples"] != 48 * len(cases) or len(cases) != 23 or
            orient["seed"] != data["seed"] or orient["tolerance"] != data["tolerance"] or
            orient["hashes"]["serial"] != orient["hashes"]["tbb"] or
            orient["groups"] != dict(directed_graph=1104, curve_close=853, curve_different=109,
                                     pole_count_different=142, mass_close=1097, mass_different=7,
                                     vertices_close=1094, vertices_exact=10,
                                     all_measured_within_tolerance=853) or
            {x // 100 for x in missed if x % 100 == 0} != cases or
            len(set(missed)) != 251 or
            Counter(i // 100 for i in missed) !=
            {int(k): v for k, v in orient["orientation_misses"].items()}):
        raise ValueError("changed orientation sensitivity or missing original pose")
    for mode, count in (("serial", 480), ("smlib", 387)):
        changes = orient["self_differences"][mode]
        if (len(changes["curve"]) != count or len(changes["mass"]) != 888 or
                any(x // 100 not in cases or not 0 < x % 100 < 48
                    for field in ("curve", "mass") for x in changes[field])):
            raise ValueError(("changed inverse transform comparison", mode))
    results = {key: ("partial", "different", name) for key in
               ("Detail::FilletMitre::Trace", "HeldKernel::FilletRadii", "HeldKernel::FilletEach")}
    results["Detail::FilletChart::Create"] = ("partial", "different", chart_name)
    return results


def check_vertex_chamfers():
    """Keep binary planner output separate from canonicalized solid boundaries."""
    name = "corner.json"
    raw = (RESULTS / name).read_bytes()
    if hashlib.sha256(raw).hexdigest() != "6a7ee6fc26498992f5dd63ad535dfc25007aa627fbbfcc58c3dad66e0f3ce895":
        raise ValueError("changed vertex chamfer evidence")
    record = json.loads(raw)
    plan = record["serial"]
    totals = sum((Counter(row) for row in plan["groups"].values()), Counter())
    if (plan != record["tbb"] or plan["samples"] != 100000 or plan["examples"] or
            plan["hashes"]["local"] != plan["hashes"]["solidcore"] or
            totals != Counter(exact=50239, rejected=49761)):
        raise ValueError("changed vertex chamfer plan, field bits or refusal")
    before = json.loads((RESULTS / "corner-before-sign.json").read_bytes())
    if (before["hashes"]["inputs"] != plan["hashes"]["inputs"] or
            before["hashes"]["solidcore"] != plan["hashes"]["solidcore"] or
            sum(group.get("different", 0) for group in before["groups"].values()) != 315):
        raise ValueError("changed signed-zero regression")
    body = record["body"]
    if (body["samples"] != 12000 or body["corners"] != 39000 or
            body["counts"] != dict(canonical_bits=3, within_tolerance=11997, volume_bits=2039) or
            body["hashes"]["serial"] != body["hashes"]["tbb"] or
            body["max_abs"]["coordinate"] >= 1.e-9 or body["max_abs"]["volume"] >= 1.e-9 or
            set(body["worst"]) != {"coordinate", "volume"}):
        raise ValueError("changed oriented corner boundaries or measured volume")
    return {key: ("partial", "different", name)
            for key in ("ChamferVertices", "HeldKernel::ChamferVertices")}


def check_sheet_cuts():
    """Keep finite imprint semantics distinct from the raw SMLib face count."""
    name = "sheet-cut.json"
    raw = (RESULTS / name).read_bytes()
    data = json.loads(raw)
    if hashlib.sha256(raw).hexdigest() != "96a0587ddfad07412b98bd63e6636aaaf347654b45d97f7f37beb0a2a739e9b0":
        raise ValueError("changed finite sheet comparison")
    for key in ("split", "trim", "mutual"):
        row = data[key]
        counts = row["counts"]
        if (row["samples"] != 10080 or row["digests"]["serial"] != row["digests"]["tbb"] or
                any(sum(group.values()) != row["samples"] for group in counts.values()) or
                any(group.get("different") or group.get("loop_start_or_order")
                    for group in counts.values()) or
                max(row["max_ordered_abs_error"].values(), default=0.) > 1.e-10):
            raise ValueError(f"changed finite sheet operation {key}")
        if key == "split":
            if (counts["smlib"]["unsplit_imprint"] != 3360 or
                    counts["serial"]["no_cut"] != counts["solidcore"]["no_cut"] or
                    counts["serial"]["split"] != 6720):
                raise ValueError("lost non-separating imprints")
        elif counts["serial"]["refused"] != counts["smlib"]["both_refused"]:
            raise ValueError("changed nearest-region refusal")
    return {
        "HeldKernel::SplitSheetWhereItCuts": ("partial", "different", name),
        "HeldKernel::TrimKeep": ("partial", "within-tolerance-samples", name),
        "HeldKernel::MutualTrim": ("partial", "bit-equal-samples", name),
    }


def check_lofts():
    """Bind each overload to its exact binary transcript and keep safety exceptions visible."""
    evidence = {}
    for method, name, rows, digest in (
            ("Surface::SkinNurbs", "skin-net.json", 100090,
             "aade17db8cc18102d13c6d63abe0cc5031e75598050cdf8f5d69c45392141247"),
            ("LoftSurface", "skin-compatible.json", 20090,
             "b3c997d3f1c9ddccbe6a50e53d318ffacf36d4dcc1f0c3eb8f451859ea77f42c")):
        raw = (RESULTS / name).read_bytes()
        report = json.loads(raw)
        groups = report["groups"]
        hashes = report["sha256"]
        if (hashlib.sha256(raw).hexdigest() != digest or report["rows"] != rows or
                sum(g["rows"] for g in groups.values()) != rows or report["examples"] or
                any(g["rows"] != g["exact"] for g in groups.values()) or
                sum(g.get("rejected", 0) for g in groups.values()) < 63 or
                not hashes["serial"] == hashes["parallel"] == hashes["smlib"]):
            raise ValueError(f"changed skin transcript for {method}")
        evidence[method] = ("partial", "bit-equal-samples", name)
    name = "loft-sheet.json"
    raw = (RESULTS / name).read_bytes()
    report = json.loads(raw)
    groups, hashes = report["groups"], report["sha256"]
    cases = report["special"]
    if (hashlib.sha256(raw).hexdigest() != "87f775098d0548e8ae620f8c9cb713a436fee4f6b946bdebafefdb4a4497c1ee" or
            report["rows"] != 100000 or sum(g["rows"] for g in groups.values()) != 100000 or
            set(groups) != {"line", "corner", "straight", "box", "reverse", "conic", "mixed", "cubic"} or
            not hashes["serial"] == hashes["parallel"] == hashes["smlib"] or
            report["examples"] or any(g["exact"] != g["rows"] for g in groups.values()) or
            set(cases) != {"circle", "cross", "retrace", "backtrack", "fold", "pinch"} or
            not cases["circle"]["serial"].startswith("1 1 4 12 8 ") or
            not cases["circle"]["smlib"].startswith("1 1 1 3 2 ") or
            any(v["serial"] != v["parallel"] or (k != "circle" and v["serial"] != "0")
                for k, v in cases.items())):
        raise ValueError("changed loft geometry, seam or contact evidence")
    evidence["HeldKernel::LoftSheet"] = ("partial", "different", name)
    return evidence


def check_path_sheets():
    """Validate both constructors, both path overloads and explicit limits of the comparison."""
    net, sheet = "translation.json", "path-sheet.json"
    raw = (RESULTS / net).read_bytes()
    report = json.loads(raw)
    hashes, groups = report["sha256"], report["groups"]
    if (hashlib.sha256(raw).hexdigest() != "4eea81ec1ba6b7dcc6d7fa18b6f08b8c79b76c38489c00c27d2bfd391e574b30" or
            report["rows"] != 100000 or report["examples"] or
            set(groups) != {"polynomial", "profile", "trajectory", "rational", "offset", "stationary"} or
            sum(g["rows"] for g in groups.values()) != 100000 or
            any(g["rows"] != g["exact"] or g["rows"] != g["accepted"] for g in groups.values()) or
            not hashes["serial"] == hashes["parallel"] == hashes["smlib"]):
        raise ValueError("changed translational control net evidence")
    raw = (RESULTS / sheet).read_bytes()
    report = json.loads(raw)
    if hashlib.sha256(raw).hexdigest() != "f0ff73c08c800fc4dc436890e0e5015388bdcbbf940dd39c5608ef0c7fd821eb":
        raise ValueError("changed path sheet transcript")
    for key, families in (("translate", 30), ("follow", 10)):
        data = report[key]
        totals, peak, hashes = data["totals"], data["peaks"], data["sha256"]
        if (len(data["groups"]) != families or totals["rows"] != 50400 or
                totals["exact_knots"] != 50400 or totals["faces"] != 90720 or
                totals["exact"] + totals["within"] != 50400 or max(peak.values()) > 1.e-12 or
                not hashes["parallel"] == hashes["serial"] == hashes["pieces"]):
            raise ValueError(f"changed wall comparison for {key}")
    raw = (RESULTS / "path-runs.json").read_bytes()
    if hashlib.sha256(raw).hexdigest() != "2054f8bd7ef290f786476f724dabfe487c5afbc412e7e9235f964f58c3f92692":
        raise ValueError("changed collinear edge transcripts")
    for data in json.loads(raw).values():
        totals, hashes = data["totals"], data["sha256"]
        if (totals["rows"] != 10080 or totals["exact"] != 9940 or
                totals["signed_zero_only"] != 140 or any(data["peaks"].values()) or
                not hashes["parallel"] == hashes["serial"] == hashes["pieces"]):
            raise ValueError("changed collinear wall topology")
    probes = report["exceptions"]
    for key in ("overlap", "crossing", "contact", "stationary", "collapsed", "returning", "smooth_follow"):
        if probes[key]["serial"] != "0" or not probes[key]["smlib"].startswith("1 "):
            raise ValueError(f"changed refusal for {key}")
    for key in ("mixed", "mixed_follow", "weighted_follow", "weighted_translate", "collinear"):
        if probes[key]["serial"] != probes[key]["smlib"] or probes[key]["serial"] == "0":
            raise ValueError(f"changed compound profile or path for {key}")
    return {"Surface::TranslateNurbs": ("reviewed-branch", "bit-equal-samples", net),
            "HeldKernel::SweepSheet": ("partial", "different", sheet),
            "HeldKernel::SweepSheet(points)": ("partial", "different", sheet)}


def check_rotations():
    """Keep the geometric constructor and the retained topology on distinct acceptance criteria."""
    net = 'revolution.json'
    raw = (RESULTS / net).read_bytes()
    report = json.loads(raw)
    groups = report['groups']
    hashes = report['sha256']
    if (hashlib.sha256(raw).hexdigest() != 'c10f2f9401d429b82928bc9830c238af1ca7521df1bbe3f74ead67cfb1e5b318' or
            report['rows'] != 100000 or report['examples'] or
            set(groups) != {'cartesian', 'tilted', 'threshold', 'weighted', 'poles'} or
            sum(g['rows'] for g in groups.values()) != 100000 or
            sum(g['accepted'] for g in groups.values()) != 98824 or
            groups['poles']['rejected'] != 1176 or
            any(g['rows'] != g['exact'] for g in groups.values()) or
            not hashes['serial'] == hashes['parallel'] == hashes['smlib']):
        raise ValueError('changed rational rotation output')

    sheet = 'revolved-sheet.json'
    raw = (RESULTS / sheet).read_bytes()
    report = json.loads(raw)
    counts = report['totals']
    hashes = report['sha256']
    peaks = report['peaks']
    if (hashlib.sha256(raw).hexdigest() != '3bca63e161b101029bef32708138c11e878857daf55d5e3c6bc673eef57e1748' or
            counts['rows'] != 100440 or len(report['groups']) != 18 or
            counts['split_topology'] != 20088 or counts['both_rejected'] != 8928 or
            counts['reference_seams'] != 22320 or counts['reference_annuli'] != 6696 or
            counts.get('different', 0) or hashes['serial'] != hashes['parallel'] or
            hashes['smlib'] == hashes['serial'] or
            max(peaks['poles'], peaks['vertices']) > 1.e-9 or
            max(peaks['split_poles'], peaks['annulus']) > 1.e-12):
        raise ValueError('changed rotational sheet evidence')
    cases = report['contacts']
    if (len(cases) != 9 or any(v['serial'] != '0' for v in cases.values()) or
            sum(v['accepted'] for v in cases.values()) != 7):
        raise ValueError('changed safety decisions for rotational sheets')
    return {'Surface::RevolveNurbs': ('reviewed-branch', 'bit-equal-samples', net),
            'HeldKernel::RevolveSheet': ('partial', 'different', sheet)}


def check_edge_patches():
    """Require the unmodified ordered comparisons for each free and fixed planar overload."""
    name = 'edge-patch.json'
    raw = (RESULTS / name).read_bytes()
    report = json.loads(raw)
    digest = 'e8a300397f69a6d8c7e3359dc01f258b9d6fa8cc74ecda5c8e4148873f76566f'
    counts = dict(smlib=100000, tilted=10000, held=20000, fixed=20000, solidcraft=4096)
    if (hashlib.sha256(raw).hexdigest() != digest or report['modes'] != 2 or
            set(report['groups']) != set(counts)):
        raise ValueError('changed edge patch evidence')
    for key, n in counts.items():
        row = report['groups'][key]
        if row['rows'] != n or row['examples'] or row['failures'] or row['peaks']['area'] > 1.e-9:
            raise ValueError(f'incomplete edge patch comparison for {key}')
        if key == 'solidcraft':
            fields = ('segments', 'decisions')
        else:
            fields = ('plane', 'incidence', 'knots')
            if row['peaks']['poles'] > 1.e-11 or row['peaks']['centroid'] > 1.e-9:
                raise ValueError(f'edge patch outside tolerance for {key}')
        if any(row['exact'][field] != n for field in fields):
            raise ValueError(f'changed edge patch structure for {key}')
    return {method: ('partial', 'within-tolerance-samples', name)
            for method in ('HeldKernel::PatchEdges', 'HeldKernel::PatchEdgesOnFace')}


def check_planar_edits():
    """Pin the shared binary64 inputs and both unnormalized topology and support streams."""
    name = 'planar-edit.json'
    report = json.loads((RESULTS / name).read_bytes())
    group = dict(count=768, exact=768, exact_support=768, exact_boundary=768)
    ops = ('planar', 'one_hole', 'all_holes', 'outer', 'offset')
    if (report['input'] != 'eea39e16c5d0cff0dd51dc63b3390d281344325f0274acc18a27146d00893c85' or
            report['reference'] != 'f9ad5b1ea3cc484197022ed972012b38e06e4fc295a1f6e4d484e21ebe81fcfe' or
            report['native'] != report['reference'] or report['count'] != 3840 or report['modes'] != 2 or
            report['groups'] != {op: group for op in ops} or report['examples'] or
            report['peaks'] != {op: dict(support=0., boundary=0.) for op in ops}):
        raise ValueError('changed planar sheet edit evidence')
    return {
        'HeldKernel::PlanarFaces': ('reviewed-branch', 'bit-equal-samples', name),
        'HeldKernel::Untrim': ('composed', 'bit-equal-samples', name),
        'HeldKernel::OffsetSurface': ('composed', 'bit-equal-samples', name),
    }


def check_face_edits():
    """Keep material orientation separate from reference parameter direction and thin refusals."""
    name = 'face-edit.json'
    raw = (RESULTS / name).read_bytes()
    report = json.loads(raw)
    totals = sum(map(Counter, report['groups'].values()), Counter())
    if (hashlib.sha256(raw).hexdigest() !=
            '1c5606a3b40908ba5f7fbf11c68e8e3ff2fc0c3586d7d9b4f25531135d326f1b' or
            report['identical_native_rows'] != 2910 or len(report['timings']) != 3 or
            totals != Counter(count=2910, same_counts=2842, directed=2842, bit_equal=200,
                              within=2642, exact_positions=200, different=18, refused=50,
                              reference_open=17, upward_differs=1055, inward_reference_faces=4483) or
            report['groups']['shell_limit']['different'] != len(report['examples']) or
            any(row['native'] != '0 0 0 0 0 0' for row in report['examples'].values())):
        raise ValueError('changed face edit evidence')
    near = 'within-tolerance-samples'
    return {
        'HeldKernel::OffsetFaces': ('composed', near, name),
        'HeldKernel::TransformFace': ('composed', near, name),
        'HeldKernel::Draft': ('composed', near, name),
        'HeldKernel::OffsetTool': ('partial', near, name),
        'HeldKernel::Shell': ('partial', 'different', name),
        'HeldKernel::Thicken': ('partial', near, name),
    }


def check_merge_faces():
    """Pin measured topology and geometry separately, including negative reference winding."""
    name = 'merge-faces.json'
    raw = (RESULTS / name).read_bytes()
    samples = json.loads(raw)
    totals = sum((Counter(values) for values in samples['groups'].values()), Counter())
    if (hashlib.sha256(raw).hexdigest() !=
            '8e8f977575e40516ab0338f260c95b9c230f132336a45b852e0acfc8f8ebb08c' or
            totals != Counter(count=5120, vertices=5120, edges=2881, supports=3953, geometry=2607,
                              directed=3604, opposite=1516, both=2004) or
            samples['groups']['binary']['both'] != 1024 or set(samples['peaks']) != {'edges', 'supports'}):
        raise ValueError('changed planar merge evidence')
    return {'HeldBody::MergeFaces': ('partial', 'different', name)}


def check_sewing():
    """Verify both directed topology and independently sampled spatial seam geometry."""
    name = 'sewing.json'
    raw = (RESULTS / name).read_bytes()
    data = json.loads(raw)
    if (hashlib.sha256(raw).hexdigest() !=
            '39c72aecaa19cf69fcee5702f26ce8ad7f78bc3dcef6cedfb5c7f8766719b863' or
            data['rows'] != 3584 or data['groups']['coincident']['opposite'] != 918 or
            data['groups']['gap']['bit_equal'] != 960 or data['groups']['gap']['refused_open'] != 960 or
            data['groups']['fractional']['bit_equal'] != 96 or data['fractional_peak'] != 0.):
        raise ValueError('changed independent face stitch evidence')
    geometry = 'seam-geometry.json'
    raw = (RESULTS / geometry).read_bytes()
    samples = json.loads(raw)
    groups = samples['groups']
    directed = samples['directed']['groups']
    if (hashlib.sha256(raw).hexdigest() !=
            '09a0b3bfe8b6619ae761528a6c8b5e842010e286e60ab82db6028ea13c402d62' or
            groups['gap']['bit_equal'] != 960 or groups['gap']['refused_open'] != 960 or
            groups['fractional']['bit_equal'] != 96 or groups['coincident']['bit_equal'] != 1536 or
            groups['fractional_random']['bit_equal'] != 1024 or groups['fractional_gap']['bit_equal'] != 1024 or
            groups['turned'] != dict(count=2048, positions=2048, spatial_samples=2048,
                                     vertices=2048, edges=2048, supports=2048, bit_equal=2048) or
            directed['turned'] != dict(count=2048, bit_equal=594, geometry_and_rings=594, opposite=1454) or
            groups['turned_wide'] != dict(count=8192, positions=8192, spatial_samples=8192,
                                          vertices=8192, edges=8192, supports=8192, bit_equal=8192) or
            directed['turned_wide'] != dict(count=8192, bit_equal=2246, geometry_and_rings=2246, opposite=5946) or
            sum(g['count'] for g in directed.values()) != 29968 or
            sum(g.get('bit_equal', 0) for g in groups.values()) != 28976 or
            sum(g.get('geometry_and_rings', 0) for g in directed.values()) != 20658 or
            sum(g.get('opposite', 0) for g in directed.values()) != 8318 or
            sum(g.get('refused_open', 0) for g in directed.values()) != 992 or
            directed['fractional_random']['geometry_and_rings'] != 1024 or
            directed['fractional_gap']['geometry_and_rings'] != 1024 or
            groups['probe']['bit_equal'] != 4096 or groups['holdout']['bit_equal'] != 10000):
        raise ValueError('changed independent seam geometry evidence')
    return {'HeldKernel::Stitch': ('partial', 'different', name + ' + ' + geometry)}


def check_sheet_edits():
    """Retain conservative refusals separately from ordinary matching operations."""
    name = 'sheet-edits.json'
    raw = (RESULTS / name).read_bytes()
    record = json.loads(raw)
    if (hashlib.sha256(raw).hexdigest() !=
            'ff43c8a816ec6e1f97b44fe56054f5a871dd985d816dca556314405e1ff6ffbd' or
            record['results']['native'] != record['results']['smlib'] or record['rows'] != 20096):
        raise ValueError('changed sheet comparison')
    for op in ('copy', 'remove', 'reverse', 'unstitch', 'stitch'):
        count = 3968 if op == 'remove' else 4032
        if record['groups'][op] != dict(count=count, equal=count, topology=count, rims=count, loops=count):
            raise ValueError(('sheet comparison', op))
    fans = RESULTS / 'sheet-fans.csv'
    if hashlib.sha256(fans.read_bytes()).hexdigest() != 'cd4fe18e2b20f4ccda97e8de56939e470a19e553e910bfbac96fcd2549567d68':
        raise ValueError('changed pinch evidence')
    with fans.open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    refused = Counter()
    for row in rows:
        degree = max(int(row[k]) for k in ('positive_x', 'positive_y', 'negative_x', 'negative_y', 'north', 'south'))
        if row['smlib_accepted'] != '1' or (row['native_accepted'] == '0') != (degree == 4):
            raise ValueError(('unsafe fan result', row))
        if degree == 4:
            refused[row['operation']] += 1
    if len(rows) != 509 or refused != dict(copy=120, remove=120):
        raise ValueError('missing pinch refusal')
    return {
        'HeldKernel::CopyFacesByIndex': ('partial', 'different', fans.name),
        'HeldKernel::RemoveFaces': ('partial', 'different', fans.name),
        'HeldKernel::ReverseFaces': ('partial', 'bit-equal-samples', name),
        'HeldKernel::UnstitchFaces': ('partial', 'bit-equal-samples', name),
        'HeldKernel::Stitch(parts)': ('partial', 'bit-equal-samples', name),
    }


def check_placements():
    """Retain the differences on curved geometry even when box vertex tables match."""
    name = 'placements.json'
    raw = (RESULTS / name).read_bytes()
    data = json.loads(raw)
    if (hashlib.sha256(raw).hexdigest() !=
            '52ecec7cff81368a0f9a744a853ac50d116c3ac1d4de144d5a9b10492775036c' or
            data['groups']['svd'] != dict(count=100000, equal=100000) or
            data['balls'] != dict(count=4096, equal=4096, fields=242)):
        raise ValueError('changed placement evidence')
    for group in ('move', 'scale', 'mirror', 'shear', 'mixed'):
        row = data['groups'][group]
        if (any(row[key] != 2048 for key in ('count', 'equal', 'topology', 'vertices', 'zones')) or
                any(row[key + '_max_relative'] >= 1.e-12 for key in ('area', 'volume')) or
                row.get('unmeasured', 0)):
            raise ValueError(('placement', group))
    holdout = data['mixed_scales']
    if (holdout['count'] != 10000 or holdout['equal'] != 10000 or holdout['fields'] != 242 or
            holdout['seed'] != 428151):
        raise ValueError('mixed scale verification')
    if len(data['round']) != 8:
        raise ValueError('missing curved placement')
    for key, row in data['round'].items():
        measured = int(key.startswith('cylinder_'))
        if row['native'][:3] != [1, 1, 1] or row['smlib'][:3] != [1, 1, measured]:
            raise ValueError(('round placement', key))
    for kind, count, tags in [('mirror', 342, 312), ('shear', 341, 0), ('mixed', 341, 0)]:
        balls = data['oblique_balls']['groups'][kind]
        if balls != dict(count=count, equal=count, sphere_tags=tags):
            raise ValueError(('ball placement', kind))
        cylinders = data['oblique_cylinders']['groups'][kind]
        if (cylinders['count'] != count or cylinders['area_equal'] or cylinders['volume_equal'] or
                cylinders['native_volume_vs_exact'] >= 1.e-9 or
                any(cylinders[field + '_max_relative'] <= 0. for field in ('area', 'volume'))):
            raise ValueError(('review cylinder integration differences', kind))
    return {
        'Detail::PrincipalScales': ('reviewed-branch', 'bit-equal-samples', name),
        'HeldBody::Moved': ('partial', 'within-tolerance-samples', name),
        'HeldBody::Transformed': ('partial', 'different', name),
    }


def check_chains():
    """Only the ordered discrete paths are compared exactly after spatial matching."""
    raw = (RESULTS / 'chains.json').read_bytes()
    report = json.loads(raw)
    paths = report['smlib']
    if (hashlib.sha256(raw).hexdigest() !=
            '1cf5e9e6efaae41b3aaaf8faaaa1862ff937c8ea0ac2a92812d0980216f6db69' or
            report['fixtures'] != 1024 or report['degrees'] != .5 or report['replays'] != 2 or
            paths['queries'] != 19968 or paths['expanded'] != 11946 or
            paths['oriented_uses'] != 82096 or paths['max_endpoint_error'] > 1.e-7):
        raise ValueError('changed SMLib tangent edge string evidence')
    return {'BodyQuery::TangentEdgeString': ('reviewed-branch', 'bit-equal-samples', 'chains.json')}


def check_rails():
    """Separate the supplied contact data from independent offset intersection and shaping."""
    raw = (RESULTS / 'rails.json').read_bytes()
    report = json.loads(raw)
    if hashlib.sha256(raw).hexdigest() != '6ac610a3b253046624cd242319c137d6320eaaf8ddba82d22fe1168c4c3ecd49':
        raise ValueError('changed linear blend evidence')
    for key, faces, poles in (('mixed', 126, 61002), ('extra', 1386, 668820)):
        group = report[key]
        if (group['faces'] != faces or group['controls'] != poles or group['replays'] != 2 or
                group['identical_lifts'] != faces or group['identical_traces'] != 0 or
                group['max_control_error'] > 1.e-8 or group['max_knot_error'] > 1.e-8 or
                group['mesh']['max_deviation'] > .01):
            raise ValueError('unexpected rail comparison')
        for role in ('wall', 'cap'):
            trace = group['trims'][role]
            if (trace['pairs'] != faces or trace['controls'] != poles or trace['identical_pairs'] or
                    trace['outside_zone'] or trace['max_gap_ratio'] > 1. or
                    trace['probes'] != 7*((poles//2-faces)//3) or
                    max(trace['max_knot_error'], trace['max_edge_error'], trace['max_uv_error'],
                        trace['max_gap_error']) > 1.e-8):
                raise ValueError(('unexpected trim comparison', key, role))
    stress = report['stress']
    if (stress['count'] != 100000 or stress['spans'] != 9815303 or stress['replays'] != 2 or
            stress['reference_case'] != 90946 or stress['max_cap_gap'] > 1.e-10 or
            stress['comparison']['wall']['max_gap'] != stress['max_wall_gap'] or
            stress['comparison']['wall']['max_gap_ratio'] > 1.):
        raise ValueError('unexpected trim sweep')
    grid = report['mixed']['finished_faces']
    if grid['points'] != 146286 or grid['max_distance'] > 1.e-8:
        raise ValueError('unexpected finished chamfer surface')
    return {'LinearBlendSurface': ('reviewed-branch', 'bit-equal-samples', 'rails.json'),
            'TraceChamferRim': ('partial', 'within-tolerance-samples', 'rails.json'),
            'ChamferRimSurface': ('partial', 'within-tolerance-samples', 'rails.json')}


def check_rim_integrals():
    """Keep identical ruled faces separate from independently traced solids."""
    name = 'rim-integrals.json'
    raw = (RESULTS / name).read_bytes()
    if hashlib.sha256(raw).hexdigest() != '959b62b3b1f213aac9414568952b0702c76265cac2ec4121f063bab022eb94e3':
        raise ValueError('changed rim integral evidence')
    report = json.loads(raw)
    for label, cases, cuts, replays in (('mixed', 100, 126, 2), ('extra', 1024, 1386, 1)):
        data = report[label]
        if (data['cases'] != cases or data['bevels'] != cuts or data['replays'] != replays or
                data['faces'] != 3*cases+cuts or data['exact_contact_integrals'] != cuts):
            raise ValueError(('incomplete ruled face integral evidence', label))
        for key in ('stock', 'scaled'):
            stats = data[key]
            if (stats['exact_body'] or stats['outside'] or stats['max_error'] > 1.e-7 or
                    stats['max_centroid'] > 1.e-7 or stats['face_fields_outside'] == 0):
                raise ValueError(('changed independent integral comparison', label, key))
    return {'RimProperties::Compute': ('partial', 'different', name)}


def check_face_properties():
    """Require complete selection coverage and keep all native closure differences visible."""
    name = 'face-properties.json'
    raw = (RESULTS / name).read_bytes()
    if hashlib.sha256(raw).hexdigest() != '83f3c985e1f899d939fe01312b5b1a1cc95cf9374ac6f8b4b5c1fb141ea595a3':
        raise ValueError('changed native face selection evidence')
    report = json.loads(raw)
    prior = json.loads((RESULTS / 'mitre-trace-charts.json').read_bytes())
    hashes = report['hashes']
    if (report['samples'] != 2000 or report['faces'] != 4000 or report['fields'] != 26 or
            report['selections'] != 63 or report['prior_integrals_only_by_axis'] != {'z': 396} or
            hashes['inputs'] != prior['hashes']['inputs'] or hashes['charts'] != prior['hashes']['smlib'] or
            hashes['serial'] != hashes['tbb'] or hashes['serial_groups'] != hashes['tbb_groups']):
        raise ValueError('incomplete face selection corpus')
    expected = dict(full_bit_equal=3992, full_refused=8, prior_error_bit_equal=438, prior_error_refused=1,
                    selected_bit_equal=3992*63, selected_refused=8*63, invalid_both=4000*3)
    gaps = report['rejected_uv_gaps']
    if (report['counts'] != expected or len(gaps) != 8 or
            not all(1.e-12 < v < 2.e-12 for v in gaps.values())):
        raise ValueError('changed native UV closure failures')
    checked = (RESULTS / 'face-properties-checks.json').read_bytes()
    if hashlib.sha256(checked).hexdigest() != 'bcc0bdf56217008d17b6512d2e45713ce7f12290ce188983ce1e0e093b25a8bd':
        raise ValueError('changed face regression evidence')
    detail = json.loads(checked)
    if (detail['full_report'] != hashlib.sha256(raw).hexdigest() or
            detail['charts'] != prior['hashes']['serial'] or
            detail['ruled_faces'] != hashlib.sha256((RESULTS / 'rim-integrals.json').read_bytes()).hexdigest() or
            detail['asan_ubsan']['after'] != hashes['serial'] or
            detail['quick']['counts']['selected_bit_equal'] != 278*63 or
            detail['quick']['counts']['selected_refused'] != 8*63 or
            not detail['cache_corruption_refused']):
        raise ValueError('missing selection replay checks')
    for mode in ('serial', 'tbb'):
        run = detail['release'][mode]
        if (run['masks'] != hashes[mode+'_groups'] or run['views'] != hashes[mode] or
                run['leaks'] != '0 leaks for 0 total leaked bytes.' or run['mitres'] != 'mitre ok 10000'):
            raise ValueError(('incomplete face regression', mode))
    return {method: ('partial', 'different', name)
            for method in ('FaceIntegrals::Compute', 'FaceIntegrals::ComputeSelected')}


def check_rim_shell():
    """Preserve native numbering differences and independently checked welds."""
    name = 'rim-shell.json'
    raw = (RESULTS / name).read_bytes()
    if hashlib.sha256(raw).hexdigest() != '559542a8d050d3526c8e4cba90af3ec73acaf03b087ac8266355e6553351a260':
        raise ValueError('changed rim shell evidence')
    data = json.loads(raw)
    expected = dict(cases=1124, faces=4884, edges=6396, uses=12792, triangles=529064,
                    raw_numbering_equal=381, zones_bit_equal=4929, mass_bit_equal=0)
    if data['totals'] != expected or data['replays'] != 1 or data['checked'] != 100:
        raise ValueError('incomplete rim shell comparison')
    for key, limit in dict(vertex=1.e-9, zone=1.e-10, uv=1.e-9, edge=1.e-9,
                           lift=1.e-9, properties=1.e-7).items():
        if not 0. < data['maxima'][key]['value'] <= limit:
            raise ValueError(('changed rim shell discrepancy', key))
    return {'Detail::PeriodicTurn::Chamfer': ('partial', 'different', name),
            'Detail::RailZone::Check': ('partial', 'within-tolerance-samples', name)}


def check_surface_pairs(reference):
    """Pin typed query streams independently of the full mitre's outstanding errors."""
    path = 'surface-pairs.json'
    data = json.loads((RESULTS / path).read_text())
    grid, native, bodies = (data[k] for k in ('generated', 'captured', 'bodies'))
    if ('NVIDIA USD BRep ' + data['reference'] != reference or
            grid['calls'] != 400000 or grid['pairs'] != 100000 or grid['repetitions'] < 3 or
            grid['counts']['hit'] != 353707 or grid['counts']['empty'] != 46293 or
            grid['sha256'] != '77c6c9c87e86f78056343202118d9be421c048b172fdb1cce424c53babfe715f' or
            not data['sanitized'] or data['sanitized_sha256'] != grid['sha256']):
        raise ValueError('changed local surface pair records')
    for mode, count in zip(('normal', 'minimum', 'maximum', 'directed'),
                           (90136, 96149, 96149, 71273)):
        if (grid['counts'][mode + '_hit'] != count or
                grid['counts'][mode + '_empty'] != 100000 - count):
            raise ValueError(('changed surface pair branch', mode))
    if (native['calls'] != 3475 or native['analytic'] != dict(hit=1304, empty=2171) or
            native['tensor'] != dict(hit=1312, empty=2163) or
            native['analytic_sha256'] != 'c1621f2431321cae084ef53c4af7c322d0749cb175fb67ca9f9bccc02143c377' or
            native['tensor_sha256'] != '3ccb1ddbab6147d201bfdb483da81f2b117ac0e22813f3af99b8931e36fd4957' or
            native['trace_sha256'] != 'cfa4ca53b17f77ab16019848d942fc0d4cef8af2423cb0248d071d8b0af2187c' or
            native['trace_sha256'] != bodies['trace_sha256']):
        raise ValueError('changed analytic fillet chart records')
    if (bodies['samples'] != 4000 or
            bodies['inputs'] != 'bb2594a99c0b6a0cfad6cc00c16e4452a0d0e054207ce50b8e5828fa2254f3bf' or
            bodies['reference'] != '6a6b5fd491a1180ce316f0aa71de6faa421e85b2c13b6eb50cf0c5f55a6d4998' or
            bodies['candidate'] != 'aa0cae3980e3efd04b191d43baaec92ce14d60cb4af8e63e76a3f8adb03ef414' or
            bodies['holdout']['different_mass_ids'] != [13270, 13726, 17710, 18010, 21130]):
        raise ValueError('changed full mitre outcomes, review before reclassifying')
    for name, differences in (('initial', 75), ('holdout', 77)):
        cohort = bodies[name]
        if (cohort['groups']['directed_graph'] != 2000 or
                len(cohort['different_curve_ids']) != differences or
                cohort['groups']['all_measured_within_tolerance'] != 2000 - differences):
            raise ValueError(('changed full mitre cohort', name))
    with (RESULTS / 'surface-pair-differences.csv').open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    errors = bodies['initial']['different_curve_ids'] + bodies['holdout']['different_curve_ids']
    if ([int(row['case_id']) for row in rows] != errors or
            [int(row['input'].split()[0]) for row in rows] != errors or
            [int(row['case_id']) for row in rows if row['mass'] == 'mass_different'] !=
            bodies['holdout']['different_mass_ids']):
        raise ValueError('incomplete fillet replay set')
    return {name: ('reviewed-branch', 'bit-equal-samples', path)
            for name in ('SolveSurfacePair', 'Detail::SolveRollPair')}


def check_fillet_rolls(reference):
    """Check observed rolls without changing the outstanding whole-solid failures."""
    path = 'fillet-rolls.json'
    data = json.loads((RESULTS / path).read_text())
    previous = json.loads((RESULTS / 'surface-pairs.json').read_text())
    captured = previous['captured']
    required = dict(bodies=4000, rolls=8000, queries=3475, found=1304, windows=6950,
                    points=440000, different_bodies=152, different_bodies_with_queries=152,
                    different_bodies_without_queries=0, different_body_queries=196,
                    different_body_rolls=304, reversed=1759, distinct_polar_radii=5443,
                    pair_sha256=captured['trace_sha256'], answers_sha256=captured['analytic_sha256'],
                    input_sha256='8efec1ca9f8ff8ed6db4715a92bd5e1dee3767358bdfb967a8a159735ed9d9e9',
                    output_sha256='ff817d9428edd987ccd1a8dd7a2fd1293a26454fcf709046f95c22a131456af8',
                    trace_sha256='0c21a8c33bed9282d6432e8f3bc3778cad50845c528422896e62fb9b562605eb')
    if ('NVIDIA USD BRep ' + data['reference'] != reference or
            any(data[key] != value for key, value in required.items()) or
            any(data[key] != data['output_sha256'] for key in ('serial', 'tbb', 'sanitized'))):
        raise ValueError('changed cylindrical roll replay')
    with (RESULTS / 'mitre-branches.csv').open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    with (RESULTS / 'surface-pair-differences.csv').open(newline='') as stream:
        errors = list(csv.DictReader(stream))
    keys = ('case_id', 'reference_poles', 'local_poles', 'mass')
    if (any(any(a[key] != b[key] for key in keys) for a, b in zip(rows, errors, strict=True)) or
            Counter(row['branch'] for row in rows) != dict(local_snap=112, native_snap=19,
                                                          native_gap_reject=14, unknown=7)):
        raise ValueError('changed first recorded mitre branches')
    for row in rows:
        if row['branch'] == 'unknown':
            continue
        if (abs(float(row['local_chord']) - float(row['native_chord'])) > 1.e-6 or
                not float(row['step']) > 0.):
            raise ValueError('unpaired mitre station')
        if row['branch'] == 'native_gap_reject':
            if not float(row['native_gap']) >= 4.e-5:
                raise ValueError('unconfirmed gap')
        elif (row['native_normal'], row['local_normal']) != (
                ('1', '0') if row['branch'] == 'native_snap' else ('0', '1')):
            raise ValueError('unconfirmed normal result')
    return {name: ('reviewed-branch', 'bit-equal-samples', path)
            for name in ('Detail::FilletRoll::Create', 'Detail::FilletRoll::Predict',
                         'Detail::RollChart::Point')}


def check_mitre_boundary(reference):
    """Validate the current executive separately from the earlier diagnostic cohorts."""
    path = 'mitre-boundary.json'
    data = json.loads((RESULTS / path).read_bytes())
    errors = RESULTS / 'mitre-boundary.csv'
    if ('NVIDIA USD BRep ' + data['reference'] != reference or
            data['samples'] != 8000 or data['seed'] != 711309 or data['tolerance'] != 1.e-9 or
            not data['tbb_equal'] or not data['sanitized_equal'] or
            hashlib.sha256(errors.read_bytes()).hexdigest() != data['differences_sha256'] or
            data['differences_sha256'] != '15e85cdbc8276fa464542fa94b1d93a003aca4ec73cf2dfd25f0c0d4aa747d39'):
        raise ValueError('changed two-radius solid evidence')
    original = json.loads((RESULTS / 'surface-pairs.json').read_bytes())['bodies']
    required = (
        ('original', original['inputs'], original['reference'], original['candidate'],
         'fed77fabd2be63df5f83aa5412b47bbe4fcf86d6be712e9be260cde7683c9add', 42, 75, 67, 5),
        ('additional', 'ce8fc45239d331f05e7227f5301cdd424ce34a485e9813efc8b4b84541532567',
         '6e906f8551fe122af5f2fe1546978b4915c0dc45514e2ac1a6a39f2ed2dcb5fb',
         '40580fb3857694eb251b9d435e658b9f5d3545a49911319448bd7cc960a1a6a9',
         'a2827c227e46bc2a7286d405a9ceb762e431d84bea37ac5f6c9c1ae81883eba1', 45, 83, 68, 7))
    with errors.open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    failed = []
    for key, inputs, native, before, current, changed, count, curve, mass in required:
        group = data[key]
        old, new = group['before'], group['current']
        stats = new['groups']
        if (group['inputs'] != inputs or group['native'] != native or
                old['sha256'] != before or new['sha256'] != current or
                group['regressions'] or group['changed_rows'] != changed or
                len(group['fixed']) != 10 or
                sorted(set(old['different_ids']) - set(new['different_ids'])) != group['fixed'] or
                set(new['different_ids']) - set(old['different_ids']) or
                new['different_mass_ids'] != old['different_mass_ids'] or
                stats['directed_graph'] != 4000 or stats['pole_count_different'] != count or
                stats['curve_different'] != curve or stats['mass_different'] != mass or
                stats['all_measured_within_tolerance'] != 4000 - count - curve):
            raise ValueError(('changed two-radius result', key))
        failed.extend(new['different_ids'])
    if len(failed) != 293 or failed != [int(row['case_id']) for row in rows]:
        raise ValueError('missing two-radius difference')
    return {key: ('partial', 'different', path)
            for key in ('Detail::FilletMitre::Trace', 'HeldKernel::FilletRadii')}


def check_rail_stock():
    """Check the complete six endpoints including signed zeros on both stock families."""
    solver = 'ef8d1ddbd677a49947ea5b4dd2b1f45f1282e6b46084ae93c1c2490b4248a783'
    for name, count, source, stock, events in (
            ('stock', 8000, '5993b1efde7a04b8461d4e3e000c45f0290dec1821b738bba7ad19561f76c703',
             'deb405e1862221e4cf455bd7b3107427247377a6335312b437ae698210f1fdf7',
             '8764735fd3c57a1886ec15c47b295c92dfef3e2443d82134bd8c72582cf32a52'),
            ('continuous', 480, '9068141e155bab88513588f8519f009c82729e0294d013807fad6e295be7ca5b',
             '402a556a70973007208f6a595e3082201f99e05ea9cbf006413e52563ca0ae29',
             '40ab1959ea3c13ee1a36f16a4b6c5cf57be0c80cef8bf8c57f7bd1afb9498edd')):
        row = json.loads((RESULTS / f'rail-{name}.json').read_bytes())
        if (row['boxes'] != count or row['inputs'] != source or row['solver_sha256'] != solver or
                row['stock'] != dict(fields=count * 36, rolls=count * 2, sha256=stock) or
                row['events'] != dict(count=count * 42, fields=count * 402, sha256=events)):
            raise ValueError(('changed rail solver trace', name))
    return {'Detail::RailBox::Solve': ('reviewed-branch', 'bit-equal-samples', 'rail-stock.json')}


def check_mitre_march(reference, fitted=False):
    """Check the entire edit separately from the legacy trim and the face integrals."""
    prefix = 'mitre-support' if fitted else 'mitre-march'
    previous = 'mitre-march' if fitted else 'mitre-boundary'
    path = prefix + '.json'
    data = json.loads((RESULTS / path).read_bytes())
    prior = json.loads((RESULTS / (previous + '.json')).read_bytes())
    errors = RESULTS / (prefix + '.csv')
    if ('NVIDIA USD BRep ' + data['reference'] != reference or
            data['samples'] != 8000 or data['seed'] != 711309 or data['tolerance'] != 1.e-9 or
            not all(data[k] for k in ('tbb_equal', 'sanitized_equal', 'each_equal')) or
            data['differences_sha256'] != hashlib.sha256(errors.read_bytes()).hexdigest() or
            len(errors.read_text().splitlines()) != 1):
        raise ValueError('unexpected stock mitre report')

    def require(result, count, expected):
        totals = result['groups']
        if (result['sha256'] != expected or result['different_ids'] or
                result['different_mass_ids'] or max(result['maxima'].values()) > 1.e-9 or
                totals['directed_graph'] != count or totals['all_measured_within_tolerance'] != count):
            raise ValueError('incomplete stock verification')

    expected_fits = {
        'original': '7dec446ac08f34b6d05f6b51e1b17fbab29278de1cc9556ee11ca97fefe627f9',
        'additional': 'fe494358f7ae75d6fdb226c7a85fb9fe067481181711cecd43c31f5e3fe535dc',
        'continuous': 'f472b17f07864143cdafbddd12f8c1bd3e3ce69e39e886c66304b192e0cd69ca',
        'orders': 'ef7fe350c1f5a699a8890716e1cc0662b7c5633e093b9751bb05fba58d259ff2',
        'charts': '1b77919f44522423192064e1652792fdc8f134a5fcd7d9bf044a1e621c33b424',
        'orientations': 'e7d8ef3926879809431f813e0fa2adcc2d957e7fa879e5f51e14c9b918db0b3b',
    }
    for key, expected in (
            ('original', '05614a86ffb74077dbf72880ad13ad7354fb54cd62f9da75621456c517d60349'),
            ('additional', '74d3fb6b2a6d186ba221618868adae3f9bb9ffa771751dc172b43a4df2694272')):
        group = data[key]
        if (any(group[k] != prior[key][k] for k in ('inputs', 'native')) or
                group['before'] != prior[key]['current'] or group['regressions'] or
                group['fixed'] != sorted(group['before']['different_ids'])):
            raise ValueError(('changed comparison baseline', key))
        require(group['current'], 4000, expected_fits[key] if fitted else expected)

    for name, count, signature, digest in (
            ('continuous', 480, 'd3d2bbe3b59cc5b65428735f9fc31c35936841f4349e6b1f713174c206dfbc6f',
             '6a61b1b82a11699c1694aded14dc54244c445bdbe36d4eca8a6f02131e1c2a06'),
            ('orders', 10016, '4b4595e24a2d53e4fc99549bd80f3a08909ae5d2617a83f8a1bf7d66d4b50906',
             'bcf1f0c04264d03bcc0b81ea7c2cf05d09e8150f8dbfe90312ed91c165df2d93')):
        row = json.loads((RESULTS / f'{prefix}-{name}.json').read_bytes())
        if (row['samples'] != count or row['reference'] != data['reference'] or
                row['native'] != signature or row['tolerance'] != 1.e-9 or not row['tbb_equal']):
            raise ValueError(('unmatched independent cohort', name))
        require(row['current'], count, expected_fits[name] if fitted else digest)
        if name == 'orders' and len(row['order_sensitive']) != 17:
            raise ValueError('changed order sensitivity')
        if name == 'continuous' and not (row['each_equal'] and row['sanitized_equal']):
            raise ValueError('incomplete continuous replay')

    for name, digest in (
            ('charts', '3d70c80fb55a063adadf50f993cc4fa3a20a43b05f13526fe9994dd7d9e9bbd4'),
            ('orientations', 'da50d40ec4ac49450b06b32f4699382b3bf933466f8db728593ec865ba9a80ca')):
        if fitted:
            digest = expected_fits[name]
        item = json.loads((RESULTS / f'{prefix}-{name}.json').read_bytes())
        old = 'mitre-trace-charts.json' if name == 'charts' else 'mitre-orientations.json'
        hashes = json.loads((RESULTS / old).read_bytes())['hashes']
        if (any(item['hashes'][k] != hashes[k] for k in ('inputs', 'smlib')) or
                any(item['hashes'][k] != digest for k in ('serial', 'tbb')) or item['tolerance'] != 1.e-9):
            raise ValueError(('unmatched chart or orientation inputs', name))
        if name == 'charts' and fitted:
            fixed = item['fixed_intervals']
            if (fixed['inputs'] != 'c994931ff9a73efb50100b849556e3c13aa58eacfbc76e9bde15ecf6fe0a8b3f' or
                    fixed['outputs'] != ['7dff53287fe9bdf52c64230040ede0b9ceaf88fad06050c5341b60f38fb06c4d'] * 3 or
                    fixed['exact_faces'] != 4000 or fixed['exact_components'] != 96000):
                raise ValueError('changed fixed-interval generator comparison')
            if (item['faces'] != 4000 or item['groups']['all_close_or_exact'] != 4000 or
                    item['groups']['support_exact'] != 436 or item['failed'] or
                    item['failed_integrals_by_column'] != [0] * 26 or
                    any(not 0. <= item['maxima'][k] <= 1.e-9
                        for k in ('support', 'uv', 'knots', 'integrals'))):
                raise ValueError('changed trimmed generator or integral output')
        elif name == 'charts':
            if (item['faces'] != 4000 or item['groups']['all_close_or_exact'] != 3592 or
                    len(item['failed']) != 408 or any(v != ['integrals'] for v in item['failed'].values()) or
                    any(item['failed_integrals_by_column'][:17]) or
                    any(item['maxima'][k] > 1.e-9 for k in ('support', 'uv', 'knots'))):
                raise ValueError('changed chart or moment errors')
        elif item['groups']['all_measured_within_tolerance'] != 1104:
            raise ValueError('unmatched oriented results')

    return {k: ('partial', 'within-tolerance-samples',
                prefix + '-charts.json' if k == 'Detail::FilletChart::Create' else path)
            for k in ('Detail::TraceRolls', 'HeldKernel::FilletRadii', 'HeldKernel::FilletEach',
                      'Detail::FilletChart::Create')}


def check_roll_stations(reference):
    """Verify independent starting points and regular predictions, not the completed curves."""
    path = 'roll-stations.json'
    measured = json.loads((RESULTS / path).read_bytes())
    cohorts = json.loads((RESULTS / 'mitre-boundary.json').read_bytes())
    fields = dict(starts=8000, trials=223029, clipped=20316, from_high=4005, from_low=3995,
                  inputs_sha256='84c2e7b4bedc9ec6685132d67254bbac7322933492a768db2cfb55e13be99246',
                  expected_sha256='76a0c432f75c3d1b479a7dcfcfe37f65450c57bc41afb7acbd36bda8e969e70c')
    if ('NVIDIA USD BRep ' + measured['reference'] != reference or
            any(measured[k] != v for k, v in fields.items()) or
            any(measured[k] != cohorts[k]['native'] for k in ('original', 'additional')) or
            any(measured[k] != fields['expected_sha256'] for k in ('serial', 'tbb', 'sanitized'))):
        raise ValueError('unexpected roll predictor results')
    return {'Detail::RollStation::' + name: ('reviewed-branch', 'bit-equal-samples', path)
            for name in ('Start', 'At', 'Predict')}


def check_roll_steps(reference):
    """Keep the two local oracles separate from the independent solid comparison."""
    native = json.loads((RESULTS / 'surface-pairs.json').read_bytes())['bodies']['reference']
    steps = dict(bodies_sha256=native, rolls=8000, calls=177002, reversed=90135,
                 midpoint_found=166980, midpoint_empty=56, first_found=1912, first_empty=7801,
                 second_found=57, second_empty=196,
                 inputs_sha256='4128c0bf2676eb0cc9c2e17f7a74481ad3a5b74d839490d53ec4da846135ea88',
                 expected_sha256='84ca7e74a9ebc6399fccbd938746bb0a85a8b7bfd114582c556c9b804afee27d')
    corrections = dict(native_sha256=native, bodies=4000, rolls=8000, candidates=2917,
                       accepted=2858, rejected=59, initial_outside=539, rejection_bodies=17,
                       known_gap_rejections=14, normal_solved=1555, normal_improved=1516,
                       plane_solved=1333, plane_improved=1317,
                       input_sha256='f575f14baf4ca8053efe040d573e76b5f06098b6e8cf3dc7aee3134efb8396d6',
                       output_sha256='6fe7398883afca40f0e249796c8499e17a451e0f064ccd8b1eb8a71dba9b216e',
                       trace_sha256='744aa72549af4cd0b73242bc072ff17587be3dede8d2165e2681e698a7c809a6')
    result = {}
    for name, path, required, key in (
            ('Detail::RollStep::Solve', 'roll-step.json', steps, 'expected_sha256'),
            ('Detail::RollCorrection::Solve', 'roll-correction.json', corrections, 'output_sha256')):
        data = json.loads((RESULTS / path).read_bytes())
        if ('NVIDIA USD BRep ' + data['reference'] != reference or
                any(data[k] != v for k, v in required.items()) or
                any(data[k] != data[key] for k in ('serial', 'tbb', 'sanitized'))):
            raise ValueError(('changed roll oracle', name))
        result[name] = ('reviewed-branch', 'bit-equal-samples', path)
    return result


def check_bridges():
    """Check independent stock construction separately from identical-support replay."""
    limits = {'pole_error': 1.e-8, 'point_error': 1.e-8, 'd1': 1.e-7, 'd2': 1.e-7, 'd3': 1.e-7}
    for name, expected in [('status', Counter(exact=576)), ('skew', Counter(exact=132, within=156))]:
        with (HERE / f'bridge-smlib-{name}.csv').open(newline='') as stream:
            rows = list(csv.DictReader(stream))
        degrees = Counter({f'1/{degree}': sum(expected.values()) // 3 for degree in (3, 5, 7)})
        if (Counter(row['local_result'] for row in rows) != expected or
                Counter(row['native_degree'] for row in rows) != degrees):
            raise ValueError(f'Unexpected {name} bridge coverage')
        for i, row in enumerate(rows):
            if int(row['case_id']) != i:
                raise ValueError(f'Unexpected {name} bridge ID at {i}')
            if name == 'status':
                if row['before_result'] != 'different':
                    raise ValueError(f'Unexpected original bridge at {i}')
            elif (row['replay_result'] != 'exact' or
                  not all(0 <= float(row[key]) <= 1.e-10 for key in ('rail_input_error', 'plane_input_error'))):
                raise ValueError(f'Unexpected skew bridge input or replay at {i}')
            for prefix in (['local_'] if name == 'status' else ['local_', 'replay_']):
                exact = row[prefix + 'result'] == 'exact'
                if (row[prefix + 'degrees'] != row['native_degree'] or
                        row[prefix + 'knots_exact'] != 'True' or
                        (exact and row[prefix + 'net_exact'] != 'True') or
                        not all(0 <= float(row[prefix + key]) <= (0 if exact else limit)
                                for key, limit in limits.items())):
                    raise ValueError(f'Unexpected {name} bridge {prefix}error at {i}')


def check_rounds():
    """Keep matched scalar samples distinct from the non-equivalent solid outputs."""
    check_bridges()
    variable = (RESULTS / 'variable.txt').read_text().splitlines()
    if 'editor 1024 refused 94 insert differences vs Rust 215 evaluation rows differing 0 samples differing 0 max error 0.0' not in variable:
        raise ValueError('Radius editor results changed')
    if not any("'J': 6000" in row and "'A': 1200" in row and
               row.endswith('section controls 7962') for row in variable):
        raise ValueError('Missing native law or arc comparisons')
    if 'per-edge arcs 1200 section controls 6435' not in variable:
        raise ValueError('Missing independent per-edge section comparisons')
    with (HERE / 'variable-status.csv').open(newline='') as stream:
        cases = list(csv.DictReader(stream))
    if (len(cases) != 612 or any(row['local'] != 'ok' for row in cases) or
            Counter(row['result'] for row in cases) !=
            Counter({'mass': 600, 'topology': 6, 'native_refused': 5, 'native_invalid-properties': 1})):
        raise ValueError('Variable solid discrepancies changed')
    with (HERE / 'variable-dense.csv').open(newline='') as stream:
        dense = list(csv.DictReader(stream))
    boxes = [r for r in cases if r['operation'] == 'B']
    if len(dense) != 576 or Counter(r['trace_result'] for r in dense) != {
            'local_refused': 11, 'mass': 565}:
        raise ValueError('Variable dense coverage changed')
    for row, sample in zip(boxes, dense, strict=True):
        if any(row[k] != v for k, v in sample.items() if k != 'trace_grid'):
            raise ValueError(('Variable lattice identity changed', row['id']))
        if row['trace_local'] == 'ok' and not (
                0. <= float(row['trace_grid']) <= float(sample['trace_grid']) <= 1.e-7):
            raise ValueError(('Variable lattice discrepancy', row['id']))
    with (HERE / 'variable-chain.csv').open(newline='') as stream:
        chains = list(csv.DictReader(stream))
    paired = [r for r in chains if r['trace_result'] == 'mass']
    rejected = {int(r['id']) for r in chains if r['trace_result'] == 'native_refused'}
    if (len(chains) != 36 or len(paired) != 31 or rejected != {7777, 7779, 7781, 7783, 7804}
            or sum(float(r['trace_grid']) <= 1.e-7 for r in paired) != 18
            or sum(float(r['native_seam']) > 1.e-7 for r in paired) != 9):
        raise ValueError('Variable-chain sample coverage changed')
    shape_fields = ('trace_first', 'trace_second', 'trace_rail', 'trace_grid', 'native_seam')
    paths = [r for r in cases if r['operation'] in ('C', 'D')]
    for row, sample in zip(paths, chains, strict=True):
        if (sample['trace_local'] != 'ok' or float(sample['trace_seam']) != 0. or
                any(row[k] != v for k, v in sample.items() if k not in shape_fields)):
            raise ValueError(('Variable-chain identity or join changed', row['id']))
        if int(row['id']) in rejected:
            if row['native'] != 'refused 1001' or any(sample[k] or row[k] for k in shape_fields):
                raise ValueError(('Variable-chain native rejection changed', row['id']))
            continue
        if (not 0. <= float(sample['trace_max_vertex']) <= 1.e-8 or
                not 0. <= float(sample['trace_rail']) <= 1.e-7 or
                not 0. <= float(sample['trace_grid']) <= 0.00273 or
                float(sample['trace_grid']) != max(float(sample[k]) for k in shape_fields[:2]) or
                any(not 0. <= float(row[k]) <= float(sample[k]) for k in shape_fields)):
            raise ValueError(('Variable-chain lattice discrepancy', row['id']))
    with (HERE / 'variable-frames.csv').open(newline='') as stream:
        frames = list(csv.DictReader(stream))
    identities = [(int(r['id']), int(r['edge'])) for r in frames]
    if (identities != [(int(r['id']), e) for r in paired for e in range(2)] or
            sum(int(r['frames']) for r in frames) != 3080 or
            Counter(r['surface'] for r in frames) != {'5': 42, '6': 13, '7': 7} or
            Counter(r['local'] for r in frames) != {'5': 49, '6': 13}):
        raise ValueError('Missing isolated section evidence')
    missed = set()
    for key, row in zip(identities, frames, strict=True):
        if (int(row['frames']) <= 0 or row['native'] != row['local'] or
                not 0. <= float(row['grid']) <= 7.188e-5):
            raise ValueError(('Isolated section drift', key))
        if float(row['grid']) > 1.e-7:
            missed.add(key)
    if missed != {(7790, 0), (7809, 0)}:
        raise ValueError(('Review changes to the isolated section results', missed))
    check_contacts(frames)
    check_sweeps()
    counts, errors = (RESULTS / 'curvature.txt').read_text().splitlines()[:2]
    counts = dict(entry.split('=') for entry in counts.split())
    errors = dict(entry.split('=') for entry in errors.split())
    if ([counts[key] for key in ('G_closed', 'G_refused', 'G_controls', 'G_bitwise')] !=
            ['146', '2', '3504', '0'] or not 1.e-7 < float(errors['G_control']) < 1.e-6):
        raise ValueError('Incomplete G2 comparison')
    report = json.loads((RESULTS / 'setback.json').read_bytes())
    if (report['rows'] != 50 or report['patch_positions'] != 16524 or
            report['jointly_accepted'] != 35 or report['positive_setbacks'] != 34 or
            len(report['reference_nonmanifold']) != 3 or len(report['unresolved_reference_success']) != 6):
        raise ValueError('Unexpected setback coverage')
    evidence = json.loads((RESULTS / 'round-replay.json').read_bytes())
    if report['local_sha256'] != evidence['setback']['outputs']:
        raise ValueError('Setback capture differs from the replay')
    corner = json.loads((RESULTS / 'g2-corner.json').read_bytes())['all']
    if ([corner[k] for k in ('cases', 'native', 'solid', 'patches')] != [60, 52, 40, 312]
            or corner['wrong_accept'] or corner['missing'] or len(corner['surface_only']) != 12
            or len(corner['joint_rejection']) != 8):
        raise ValueError('Incomplete G2 corner evidence')
    with (RESULTS / 'lip.csv').open(newline='') as stream:
        rims = list(csv.DictReader(stream))
    if len(rims) != 96 or any(int(row['id']) != i or row['same_counts'] != '0' or
                              any(not 0 <= float(row[name]) <= 1e-8 for name in
                                  ('area_relative', 'volume_relative'))
                              for i, row in enumerate(rims)):
        raise ValueError('Unexpected raised rim correspondence')
    with (HERE / 'removing-status.csv').open(newline='') as stream:
        removing = list(csv.DictReader(stream))
    if (len(removing) != 434 or
            any(int(row['case_id']) != i or row['local_dropped'] != row['solidcore_dropped']
                for i, row in enumerate(removing)) or
            sum('1' in row['local_dropped'] for row in removing) != 303 or
            Counter(row['smlib_result'] for row in removing) !=
            Counter({'reference-refused': 316, 'both-refused': 113, 'different': 3, 'within': 2}) or
            Counter(row['solidcore_result'] for row in removing) !=
            Counter({'exact': 2, 'within': 318, 'both-refused': 113, 'different': 1})):
        raise ValueError('Standard and overflow-first fillet comparisons changed')
    with (RESULTS / 'taper.csv').open(newline='') as stream:
        tapers = list(csv.DictReader(stream))
    if len(tapers) != 64 or any(not 0 < float(row['volume']) or
                                float(row['smlib_volume']) == float(row['volume']) for row in tapers):
        raise ValueError('Unexpected tapered fillet differences')
    return {
        'HeldKernel::BlendBetween': ('partial', 'within-tolerance-samples',
                                     '../../bridge-smlib-status.csv + ../../bridge-smlib-skew.csv'),
        'RadiusSpline::Jet': ('reviewed-branch', 'bit-equal-samples', 'variable.txt'),
        'Detail::VariableArc': ('reviewed-branch', 'bit-equal-samples', 'variable.txt'),
        'Detail::RefineVariableTrace': ('partial', 'different', '../../variable-stations.csv'),
        'Detail::VariableSections::Contact': (
            'partial', 'bit-equal-samples', '../../variable-contacts.csv'),
        'Detail::VariableSections::Include': (
            'partial', 'bit-equal-samples', '../../variable-frames.csv'),
        'HeldKernel::FilletVariable': ('partial', 'different', '../../variable-status.csv'),
        'HeldKernel::FilletVariableChain': ('partial', 'different', '../../variable-status.csv'),
        'HeldKernel::FilletVariableChain(fit)': ('partial', 'different', '../../variable-chain.csv'),
        'HeldKernel::FilletTapered': ('partial', 'different', 'taper.csv'),
        'HeldKernel::FilletG2': ('partial', 'different', 'curvature.txt'),
        'HeldKernel::RaiseBand': ('partial', 'different', 'lip.csv'),
        'HeldKernel::FilletG2Corners': ('partial', 'different', 'g2-corner.json'),
        'HeldKernel::FilletSetback': ('partial', 'different', 'setback.json'),
        'FilletRemoving': ('partial', 'different', '../../removing-status.csv'),
        'HeldKernel::FilletRemoving': ('partial', 'different', '../../removing-status.csv'),
    }


def check_radius_laws():
    name = 'radius-audit.csv'
    with (HERE / name).open(newline='') as src:
        rows = list(csv.DictReader(src))
    counts = {'Create': 27864665, 'Greville': 5508133, 'Evaluate': 9809530,
              'Reversed.profile': 27864665, 'Reversed.value': 9809530,
              'Insert.profile': 28404665, 'Insert.value': 10025530}
    if (len(rows) != 21 or
            {(int(r['degree']), r['operation']) for r in rows} !=
            {(d, op) for d in range(1, 4) for op in counts} or
            any(int(r['cases']) != 36000 or int(r['changed_fields']) or
                int(r['changed_cases']) or float(r['peak_absolute']) for r in rows) or
            any(sum(int(r['fields']) for r in rows if r['operation'] == op) != n
                for op, n in counts.items())):
        raise ValueError('Canonical radius law evaluation or refinement changed')
    return {'RadiusSpline::'+op.split('.')[0]: ('reviewed-branch', 'bit-equal-samples', name)
            for op in counts}


def check_contacts(frames):
    """Bind the count comparison to individual original stations and rotated controls."""
    with (HERE / 'variable-contacts.csv').open(newline='') as stream:
        contacts = list(csv.DictReader(stream))
    expected = {(row['id'], row['edge']): int(row['frames']) for row in frames}
    if (len(contacts) != 3080 or
            len({(c['id'], c['edge'], c['station']) for c in contacts}) != len(contacts) or
            Counter((c['id'], c['edge']) for c in contacts) != expected or
            sum(int(c['initial']) for c in contacts) != 15461 or
            sum(int(c['common']) for c in contacts) != 16159 or
            sum(int(c['refit']) for c in contacts) != 698):
        raise ValueError('Incomplete world-space contact replay')
    for c in contacts:
        if (not 0. < float(c['degrees']) < 180. or
                not -3.000001 <= float(c['z']) <= 27.000001 or
                any(int(c[pass_name + '_different']) or float(c[pass_name + '_max']) != 0.
                    for pass_name in ('initial', 'common'))):
            raise ValueError(('Contact coordinates changed', c))
    larger = [c for c in contacts if c['initial'] == '6']
    if (len(larger) != 61 or len({(c['id'], c['edge']) for c in larger}) != 13 or
            any(-1.e-7 <= float(c['z']) <= 20.0000001 for c in larger)):
        raise ValueError('Unexpected extension angle distribution')
    rotations = json.loads((HERE / 'variable-rotations.json').read_bytes())
    counts = rotations['counts']
    if (rotations['groups'] != 12500 or rotations['different'] or rotations['max_error'] != 0.
            or rotations['worst'] is not None):
        raise ValueError('Incomplete rotated contact replay')
    for name, total in (('initial', 550240), ('common', 671256)):
        widths = [(int(k[-1]), v) for k, v in counts.items() if k.startswith(name)]
        if sum(v for _, v in widths) != 100000 or sum(n * v for n, v in widths) != total:
            raise ValueError(('Changed control count', name))


def check_face_mass(primary, holdout):
    """Tie each group of face contributions to the independent dense comparison."""
    with (HERE / 'variable-face-mass.csv').open(newline='') as stream:
        rows = iter(list(csv.DictReader(stream)))
    cases = [('0x5EED031', primary[885]), ('0x5EED032', holdout[856]), ('0x5EED032', holdout[888])]
    for seed, case in cases:
        totals = Counter()
        for group in ('bottom', 'top', 'bands', 'walls', 'total'):
            row = next(rows)
            if (row['seed'], row['id'], row['group']) != (seed, case['id'], group):
                raise ValueError(('Unexpected face group', seed, case['id'], group))
            for prop in ('area', 'volume'):
                delta = float(row['delta_' + prop])
                actual = float(row['local_' + prop]) - float(row['native_' + prop])
                if not abs(delta - actual) <= 1.e-10:
                    raise ValueError(('Inconsistent signed difference', row))
                if group != 'total':
                    totals[prop] += delta
                elif not (abs(totals[prop] - delta) <= 1.e-8 and
                          abs(abs(delta) - float(case[prop + '_error'])) <= 1.e-8):
                    raise ValueError(('Face contributions do not reproduce sweep', row))
    if next(rows, None) is not None:
        raise ValueError('Unexpected extra face contributions')


def check_sweep_holdout(primary):
    """Check the unseen laws separately, including all invalid or rejected originals."""
    with (HERE / 'variable-sweep-holdout.csv').open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    generator = runpy.run_path(str(HERE / 'variable-sweeps.py'))
    check_face_mass(primary, rows)
    inputs = {row['input'].partition(' ')[2] for row in primary + rows}
    if len(inputs) != 2048:
        raise ValueError('Duplicate or missing split sweep inputs')
    for batch, seed in ((primary, 0x5EED031), (rows, 0x5EED032)):
        for index, (row, case) in enumerate(zip(batch, generator['generate'](seed), strict=True)):
            if (int(row['id']) != index or int(row['group']) != index // 128 or
                    row['input'] != generator['encode']([(index, case)]).strip()):
                raise ValueError(('Unexpected sweep input', seed, index))
    if (Counter(row['result'] for row in rows) !=
            {'mass': 1006, 'local_refused': 1, 'native_refused': 15, 'native_invalid-manifold': 2}
            or {r['id'] for r in rows if r['local'] == 'refused'} != {'992'}
            or {r['id'] for r in rows if r['native'] == 'invalid-manifold'} != {'796', '830'}):
        raise ValueError('Review split sweep holdout statuses')
    for row in rows:
        if row['local'] == 'refused':
            if row['native'] != 'ok' or row['result'] != 'local_refused':
                raise ValueError(('Unexpected refusal', row['id']))
            continue
        expected = 'mass' if row['native'] == 'ok' else 'native_' + row['native']
        if (row['local'] != 'ok' or row['result'] != expected or float(row['join']) != 0.
                or int(row['local_flip']) or float(row['local_back']) != 0.):
            raise ValueError(('Holdout shell or orientation changed', row['id']))
    paired = [r for r in rows if r['result'] == 'mass']
    if (sum(float(r['rail']) <= 1.e-7 for r in paired) != 917 or
            sum(max(float(r['first']), float(r['second'])) <= 1.e-7 for r in paired) != 477 or
            sum(int(r['native_flip']) for r in paired) != 684 or
            {r['id'] for r in paired if float(r['native_back']) > 1.e-9}
            != {'800', '809', '812', '853', '861'}):
        raise ValueError('Review holdout geometry changes')
    for i in (856, 888):
        if any(not float(rows[i][key]) <= 1.e-7 for key in ('first', 'second')):
            raise ValueError(('Adjusted extension regression', i))
    with (HERE / 'variable-rail-check.csv').open(newline='') as stream:
        rails = list(csv.DictReader(stream))
    for row, (low, side) in zip(rails, [(0, 0), (0, 1), (6, 0), (6, 1)], strict=True):
        interval = ('39', '70', '108') if low else ('0', '', '')
        if ((int(row['low']), int(row['side']), int(row['samples'])) != (low, side, 513)
                or (row['reversed'], row['first'], row['last']) != interval
                or not (1.50 < float(row['projection']) < 1.51 if not low else
                        -.073 < float(row['projection']) < -.072)):
            raise ValueError('Review native sweep 992 rail derivatives')
    # The second band must no longer gain a spurious station at the extension limit.
    with (HERE / 'variable-raw-contacts.csv').open(newline='') as stream:
        contacts = [row for row in csv.DictReader(stream) if row['id'] == '967' and row['edge'] == '1']
    for solver in ('smlib', 'after'):
        trace = [row for row in contacts if row['solver'] == solver]
        if (len(trace) != 25 or not 26.9999900001 < float(trace[19]['z']) < 26.9999900004
                or not 1.e-9 < 27. - float(trace[-1]['z']) < 3.e-9):
            raise ValueError(('Review sweep 967 clipped stations', solver))


def check_sweeps():
    """Keep rejected originals and deviations in dense split-sweep regression totals."""
    with (HERE / 'variable-sweeps.csv').open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    check_sweep_holdout(rows)
    paired = [r for r in rows if r['native'] == 'ok']
    if (len(rows) != 1024 or len(paired) != 1001 or
            Counter(r['result'] for r in rows) != {'mass': 1001, 'native_refused': 23}):
        raise ValueError('Incomplete dense sweep evidence')
    for i, row in enumerate(rows):
        if (int(row['id']) != i or int(row['group']) != i // 128 or
                not row['input'].startswith(f'{i} C ') or row['local'] != 'ok' or
                float(row['join']) != 0. or int(row['local_flip']) or float(row['local_back']) != 0.):
            raise ValueError(('Sweep topology or orientation changed', i))
    if (sum(float(r['rail']) <= 1.e-7 for r in paired) != 921 or
            sum(max(float(r['first']), float(r['second'])) <= 1.e-7 for r in paired) != 525 or
            sum(float(r['native_join']) > 1.e-7 for r in paired) != 388 or
            sum(int(r['native_flip']) for r in paired) != 1921 or
            {int(r['id']) for r in paired if int(r['native_flip'])} != {773, 796, 857, 874, 946}):
        raise ValueError('Review changed dense sweep geometry')

    with (HERE / 'variable-through.csv').open(newline='') as stream:
        steps = list(csv.DictReader(stream))
    keys = [('0x5EED031', 885, 53, 63), ('0x5EED032', 856, 86, 99), ('0x5EED032', 888, 81, 87)]
    expected = [(seed, index, stage, count) for seed, index, raw, balanced in keys
                for stage, count in [('raw', raw), ('balanced', balanced)]]
    for step, (seed, index, stage, count) in zip(steps, expected, strict=True):
        if (step['seed'] != seed or int(step['id']) != index or step['stage'] != stage or
                any(int(step[key]) != count for key in ('native_count', 'local_count', 'matching_prefix')) or
                any(not 0. <= float(step['max_' + key]) <= 1.e-7
                    for key in ('parameter', 'z', 'radius', 'dz', 'dr')) or
                any(not abs(float(step['native_' + key]) - float(step['local_' + key])) <= 1.e-7
                    for key in ('cap_parameter', 'step', 'z', 'radius'))):
            raise ValueError(('Review adjusted extension trace', seed, index))
    if any(not float(rows[885][key]) <= 1.e-7 for key in ('first', 'second')):
        raise ValueError('Extension midpoint or through point regression in sweep 885')

    interior = [r['id'] for r in paired
                if max(float(r['rail']), float(r['native_join'])) <= 1.e-7
                and max(float(r['first']), float(r['second'])) > 1.e-7]
    with (HERE / 'variable-midline.csv').open(newline='') as stream:
        lines = list(csv.DictReader(stream))
    if (len(interior) != 38 or [r['id'] for r in lines] != interior or
            any(not 1 <= int(r[key + '_index']) <= 1023 or not 0. <= float(r[key]) < .006
                for r in lines for key in ('first', 'second')) or
            sum(max(float(r['first']), float(r['second'])) <= 1.e-7 for r in lines) != 1 or
            max(lines, key=lambda r: float(r['first']))['id'] != '228' or
            max(lines, key=lambda r: float(r['second']))['id'] != '663'):
        raise ValueError('Review changed equal-height sweep evidence')

    with (HERE / 'variable-stations.csv').open(newline='') as stream:
        traces = list(csv.DictReader(stream))
    if ([(r['id'], r['edge']) for r in traces] != [(r['id'], e) for r in paired for e in ('0', '1')] or
            [sum(int(r[k]) for r in traces) for k in ('raw', 'balanced', 'inserted', 'inside')]
            != [43446, 109795, 66526, 2094] or
            any(not 0 <= int(r['inside']) <= int(r['inserted']) < int(r['balanced']) or
                not 0. <= float(r['inside_position']) <= 1.e-7 or
                not 0. <= float(r['inside_tangent']) <= float(r['tangent']) < 2. or
                not float(r['inside_position']) <= float(r['position']) < 15. for r in traces) or
            sum(float(r['position']) > 1.e-7 for r in traces) != 245 or
            sum(float(r['tangent']) > 1.e-7 for r in traces) != 254 or
            {(r['id'], r['edge']) for r in traces if float(r['inside_tangent']) > 1.e-7}
            != {('430', '0'), ('501', '0')}):
        raise ValueError('Review changed station evidence')


def check_intersection_traces():
    """Verify native statuses, every regular trace and both cap integration paths."""
    with (HERE / 'intersection-trace.csv').open(newline='') as stream:
        traces = iter(list(csv.DictReader(stream)))
    with (HERE / 'variable-caps.csv').open(newline='') as stream:
        caps = iter(list(csv.DictReader(stream)))
    suites = [('0x5EED031', 'variable-sweeps.csv', (1896, 18545, 155529, 815565, 2002)),
              ('0x5EED032', 'variable-sweep-holdout.csv', (1905, 18680, 156690, 821550, 2014))]
    for seed, path, expected in suites:
        with (HERE / path).open(newline='') as stream:
            inputs = list(csv.DictReader(stream))
        totals = Counter()
        for i, case in zip(range(1024), inputs, strict=True):
            key = (seed, str(i), case['native'])
            trace = next(traces)
            if (tuple(trace[k] for k in ('seed', 'id', 'native')) != key or
                    trace['bit_equal'] != trace['traces'] or float(trace['max_delta']) != 0.):
                raise ValueError(('Intersection mismatch', key))
            for name in ('traces', 'stations', 'controls', 'values'):
                totals[name] += int(trace[name])
            if int(trace['values']) != 20 * int(trace['traces']) + 5 * int(trace['controls']):
                raise ValueError(('Incomplete intersection data', key))
            curved = 0
            for cap in (('bottom', 'top') if case['native'] == 'ok' else ('',)):
                face = next(caps)
                if tuple(face[k] for k in ('seed', 'id', 'native', 'cap')) != (*key, cap):
                    raise ValueError(('Unexpected cap', key))
                if not cap:
                    if any(face[k] for k in list(face)[4:]):
                        raise ValueError(('Invalid shell produced cap data', key))
                    continue
                totals['caps'] += 1
                curved += face['edges'] == '5'
                area, volume = float(face['area']), float(face['volume'])
                if (face['edges'] not in ('4', '5') or face['uv_bits'] != '1' or
                        not area > 0. or not abs(volume - (20. if cap == 'top' else 0.) * area) < 1.e-8 or
                        any(float(face[k]) != 0. for k in ('uv_area_delta', 'uv_volume_delta')) or
                        any(not abs(float(face[k])) <= 1.e-7 for k in ('fan_area_delta', 'fan_volume_delta'))):
                    raise ValueError(('Cap integration mismatch', key, cap))
            if case['native'] == 'ok' and curved != int(trace['traces']):
                raise ValueError(('Trace and cap count differ', key))
        if tuple(totals[k] for k in ('traces', 'stations', 'controls', 'values', 'caps')) != expected:
            raise ValueError(('Incomplete intersection suite', seed, totals))
    if next(caps, None) is not None or next(traces, None) is not None:
        raise ValueError('Unexpected extra intersection data')
    return 'reviewed-branch', 'bit-equal-samples', 'intersection-trace.csv'


def check_variable_step():
    def read(name):
        with (HERE / f'variable-{name}.csv').open(newline='') as stream:
            return list(csv.DictReader(stream))

    steps = read('step')
    if [sum(int(r[k]) for r in steps) for k in ('calls', 'nonzero', 'asymmetric')] != [7901, 5329, 7725]:
        raise ValueError('Changed through-point coverage')
    totals = Counter()
    gained, refused = set(), set()
    unchanged = ('id', 'input', 'native', 'native_join', 'native_flip', 'native_back')
    for batch, name in enumerate(('sweeps', 'holdout')):
        before, after = read('limits-' + name), read('step-' + name)
        for i, a, b in zip(range(1024), before, after, strict=True):
            key = (batch, i)
            step = steps[batch * 1024 + i]
            if (int(step['seed'], 16) != 0x5EED031 + batch or int(step['id']) != i or
                    int(step['step_errors']) or int(step['parameter_errors']) or int(b['id']) != i or
                    any(a[k] != b[k] for k in unchanged)):
                raise ValueError(('Changed native step or input', key))
            totals[b['result']] += 1
            if b['local'] == 'ok':
                if float(b['join']) != 0 or int(b['local_flip']) or not 0 <= float(b['local_back']) <= 1.e-9:
                    raise ValueError(('Invalid local section', key))
            elif a['local'] == 'ok':
                refused.add(key)
            if b['result'] == 'within_tolerance':
                if (b['local'] != 'ok' or b['native'] != 'ok' or
                        any(not 0 <= float(b[k]) <= 1.e-7 for k in ('first', 'second', 'area_error', 'volume_error'))):
                    raise ValueError(('Invalid whole-body match', key))
                if a['result'] != b['result']:
                    gained.add(key)
            elif a['result'] == 'within_tolerance':
                raise ValueError(('Through-point regression', key))
    if (len(steps) != 2048 or gained != {(0, 1005), (1, 798), (1, 877)} or
            refused != {(0, 843), (1, 831), (1, 951)} or
            totals != Counter(within_tolerance=1092, mass=818, local_refused=103, native_refused=35)):
        raise ValueError(('Changed whole-body coverage', totals, gained, refused))
    return 'partial', 'bit-equal-samples', 'variable-step.csv'


def check_variable_shrink():
    """Check physical knot spacing independently of trimming and whole-body acceptance."""
    def read(name):
        with (HERE / f'variable-{name}.csv').open(newline='') as stream:
            return list(csv.DictReader(stream))

    spacing = read('spacing')
    for i, row in zip(range(10), spacing, strict=True):
        invalid = 4054 if i == 5 else 0
        if list(map(int, row.values())) != [i, 10000, invalid, 10000 if i == 9 else 0,
                                           12 * (10000 - invalid), 0]:
            raise ValueError(('Changed knot spacing', row))
    after = read('shrink')
    before = read('shrink-before')
    if (len(before) != 2400 or len(after) != 4800 or
            sum(int(r['different']) != 0 for r in before) != 1600 or
            sum(int(r['fields']) for r in after) != 443200):
        raise ValueError('Changed short-span coverage')
    for i, row in enumerate(after):
        if (list(map(int, row.values()))[:4] != [i, i // 6 % 4, i % 6, 1] or
                int(row['fields']) <= 0 or int(row['different'])):
            raise ValueError(('Trimmed chart mismatch', row))
        if i < len(before) and any(row[k] != before[i][k] for k in row if k != 'different'):
            raise ValueError(('Changed trim comparison', row))
    iso = read('iso')
    baseline = read('limits-sweeps') + read('limits-holdout')
    losses = read('shrink-extensions')
    keys = set()
    for row in losses:
        key = (row['seed'], row['id'])
        index = int(row['id']) + 1024 * (row['seed'] == '0x5EED032')
        sample = iso[index]
        if (key in keys or (sample['seed'], sample['id']) != key or
                row['before'] != baseline[index]['result'] or row['after'] != 'local_refused' or
                row['native_invalid_drops'] != sample['invalid']):
            raise ValueError(('Changed extension regression', row))
        keys.add(key)
    if (len(keys) != 144 or sum(r['before'] == 'within_tolerance' for r in losses) != 77 or
            sum(int(r['native_invalid_drops']) > 0 for r in losses) != 141):
        raise ValueError('Changed untrimmed extension evidence')
    return {
        'Detail::VariableChart::Conditioned': ('partial', 'bit-equal-samples', 'variable-spacing.csv'),
        'Detail::VariableChart::Shrink': ('partial', 'bit-equal-samples', 'variable-shrink.csv'),
    }


def check_variable_closure():
    """Verify native trim endpoints independently of spatial seams and mass errors."""
    def ratio(a, b):
        return abs(a - b) / (1.e-12 * (1. + max(abs(a), abs(b))))

    def read(name):
        with (HERE / f'variable-{name}.csv').open(newline='') as stream:
            return list(csv.DictReader(stream))

    totals = Counter()
    cases = read('limits-sweeps') + read('limits-holdout')
    evidence = read('closure')
    for i, (case, row, iso) in enumerate(zip(cases, evidence, read("iso"), strict=True)):
        seed = ('0x5EED031', '0x5EED032')[i // 1024]
        if row['seed'] != seed or any(case[k] != row[k] for k in ('id', 'result', 'native')):
            raise ValueError(('Changed closure case', row))
        native_open = False
        local_open = False
        for prefix in ('', 'local_'):
            values = [row[prefix + name] for name in ('previous_u', 'previous_v', 'start_u', 'start_v')]
            if not any(values):
                if not prefix and (case['native'] == 'ok' or row['ratio'] or row['face'] or row['join']):
                    raise ValueError(('Missing native trim', row))
                continue
            a, b, c, d = map(float, values)
            gap = max(ratio(a, c), ratio(b, d))
            if prefix:
                if case['local'] != 'refused' or not gap > 1.:
                    raise ValueError(('Unexpected local gap', row))
                local_open = True
            else:
                if (case['native'] != 'ok' or gap != float(row['ratio']) or
                        int(row['face']) not in (0, 1) or not 0 <= int(row['join']) < 5):
                    raise ValueError(('Unexpected native gap', row))
                native_open = gap > 1.
        if (iso['seed'] != seed or iso['id'] != row['id'] or
                bool(int(iso['open'])) != native_open):
            raise ValueError(('Native trim and independent replay disagree', row))
        totals[native_open, local_open] += 1
        if (local_open and not native_open and row['native'] == 'ok' and
                float(case['native_join']) <= 1.e-7):
            totals['isolated'] += 1
    for row in read('limits'):
        if row['previous_u']:
            index = int(row['id']) + (1024 if row['seed'] == '0x5eed032' else 0)
            if any(float(row[k]) != float(evidence[index]['local_' + k])
                   for k in ('previous_u', 'previous_v', 'start_u', 'start_v')):
                raise ValueError(('Changed rejected endpoint', row))
    if (totals != Counter({(False, False): 1881, (True, False): 76, (True, True): 49,
                           (False, True): 42, 'isolated': 23}) or
            hashlib.sha256((HERE / 'variable-closure.csv').read_bytes()).hexdigest() !=
            '4bf48ddf5777b5395c2b24be8a86e413d5a29e6177689680ebe015003cb38655'):
        raise ValueError(('Review measured UV gaps', totals))


def check_variable_limits():
    """Require safe joins and preserve every previously accepted split-chain model."""
    def read(name):
        with (HERE / f'variable-{name}.csv').open(newline='') as stream:
            return list(csv.DictReader(stream))

    refused = set()
    totals = Counter()
    for seed, group in (('0x5eed031', 'sweeps'), ('0x5eed032', 'holdout')):
        prior = read('through-' + group)
        current = read('limits-' + group)
        for i, (a, b) in enumerate(zip(prior, current, strict=True)):
            if b['id'] != str(i) or any(a[k] != b[k] for k in
                    ('input', 'native', 'native_join', 'native_flip', 'native_back')):
                raise ValueError(('Changed limit reference', seed, i))
            totals[b['result']] += 1
            if a['result'] == 'within_tolerance' and b['result'] != a['result']:
                raise ValueError(('Lost accepted chain', seed, i))
            if b['local'] != 'ok':
                if a['local'] == 'ok':
                    refused.add((seed, i))
                continue
            if float(b['join']) or int(b['local_flip']) or not 0. <= float(b['local_back']) <= 1.e-9:
                raise ValueError(('Unsafe extended chain', seed, i))
            if b['native'] != 'ok':
                continue
            totals['rails'] += 0. <= float(b['rail']) <= 1.e-7
            if b['result'] == 'within_tolerance' and not all(
                    0. <= float(b[k]) <= 1.e-7 for k in ('first', 'second', 'area_error', 'volume_error')):
                raise ValueError(('Extended chain outside tolerance', seed, i))
    if totals != Counter(within_tolerance=1089, mass=819, local_refused=104,
                         native_refused=36, rails=1904):
        raise ValueError(('Changed limit results', totals))
    if refused != {('0x5eed031', i) for i in (445, 703, 754)} | {('0x5eed032', 663)}:
        raise ValueError(('Changed UV rejections', refused))
    bands = read('limits')
    keys = [(s, i, j) for s, ids in (('0x5eed031', (194, 445, 600, 703, 754, 885)),
                                    ('0x5eed032', (377, 663, 697, 891))) for i in ids for j in range(2)]
    for key, row in zip(keys, bands, strict=True):
        counts = int(row['native_count']), int(row['local_count'])
        if (row['seed'], int(row['id']), int(row['band'])) != key:
            raise ValueError(('Missing limit band', key))
        if key == ('0x5eed031', 600, 0):
            if counts != (3, 46):
                raise ValueError(('Review unresolved station difference', key, counts))
        elif counts[0] != counts[1]:
            raise ValueError(('Changed limit stations', row))
        if key[:2] in refused:
            a, b = float(row['previous_u']), float(row['start_u'])
            if not abs(a - b) > 1.e-12 * (1. + max(abs(a), abs(b))):
                raise ValueError(('Missing UV gap', row))
    if bands[1]['native_tail'] != bands[1]['local_tail'] or int(bands[1]['local_count']) != 52:
        raise ValueError('Changed clipped tail of chain 194')


def check_variable_through():
    """Validate physical span and integral evidence against both full, independent sweeps."""
    def read(name):
        with (HERE / f'variable-through-{name}.csv').open(newline='') as source:
            return list(csv.DictReader(source))

    focus = {}
    gains = set()
    dense_gains = set()
    totals = Counter()
    for group, seed in (('sweeps', '0x5EED031'), ('holdout', '0x5EED032')):
        with (HERE / f'variable-difference-{group}.csv').open(newline='') as stream:
            old = list(csv.DictReader(stream))
        for i, (a, b) in enumerate(zip(old, read(group), strict=True)):
            if b['id'] != str(i) or any(a[k] != b[k] for k in
                    ('input', 'native', 'local', 'native_join', 'native_flip', 'native_back')):
                raise ValueError(('Through-point status or input changed', group, i))
            totals[b['result']] += 1
            if b['local'] != 'ok':
                continue
            if float(b['join']) or int(b['local_flip']) or not 0. <= float(b['local_back']) <= 1.e-9:
                raise ValueError(('Unsafe through point', group, i))
            if b['native'] != 'ok':
                continue
            before, after = (all(0. <= float(r[k]) <= 1.e-7 for k in ('first', 'second'))
                             for r in (a, b))
            if a['result'] == 'mass' and before:
                focus[seed, b['id']] = (a, b)
            if b['result'] == 'within_tolerance':
                if not all(0. <= float(b[k]) <= 1.e-7 for k in ('area_error', 'volume_error')):
                    raise ValueError(('Through-point mass', group, i))
                if a['result'] == 'mass':
                    gains.add((group, i))
                if after and (not before or a['result'] == 'mass'):
                    dense_gains.add((group, i))
                totals['dense'] += after
            if a['result'] == 'within_tolerance' and (b['result'] != a['result'] or (before and not after)):
                raise ValueError(('Through-point regression', group, i))
    expected = {('sweeps', i) for i in (535, 551, 559, 578, 583, 630)}
    expected.update(('holdout', i) for i in (512, 518, 544, 545, 615, 627))
    if (len(focus) != 21 or gains != expected or dense_gains != expected | {('sweeps', 638)} or
            totals != Counter(within_tolerance=1015, dense=1013, mass=892,
                              local_refused=105, native_refused=36)):
        raise ValueError(('Changed through-point evidence', gains, dense_gains, totals))
    keys = [(s, i, str(j)) for s, i in focus for j in range(2)]
    for phase, column in (('before', 0), ('after', 1)):
        faces = read(phase + '-faces')
        groups = ('bottom', 'top', 'bands', 'walls', 'total', 'first_projected', 'second_projected')
        if [(r['seed'], r['id'], r['group']) for r in faces] != [
                (s, i, g) for s, i in focus for g in groups]:
            raise ValueError('Incomplete face evidence')
        for r in faces:
            if r['group'] == 'total':
                case = focus[r['seed'], r['id']][column]
                for prop in ('area', 'volume'):
                    if not abs(abs(float(r['delta_' + prop])) - float(case[prop + '_error'])) < 1.e-10:
                        raise ValueError(('Independent face sum', r))
        spans = read(phase + '-spans')
        chords = read(phase + '-chords')
        if ([(r['seed'], r['id'], r['band']) for r in spans] != keys or
                [(r['seed'], r['id'], r['face']) for r in chords] != keys or
                sum(r['native_spans'] != r['local_spans'] for r in spans) != (5 if column == 0 else 1)):
            raise ValueError('Changed split-band span counts')
        comparable = [r for r in chords if r['chord_area']]
        if len(comparable) != 37 or any(
                not abs(float(r[k]) - float(r['chord_' + k])) < 1.e-10
                for r in comparable for k in ('area', 'volume')):
            raise ValueError('Changed chord comparison')
    pairs = read('samples')
    if (Counter((r['seed'], r['id']) for r in pairs) != Counter({k: 6 for k in focus}) or
            any(float(r[side + '_x']) != (float(r[side + '0_x']) + float(r[side + '1_x'])) / 2.
                for r in pairs for side in ('forward', 'backward'))):
        raise ValueError('Incomplete or inconsistent through-point pairs')


def check_variable_difference():
    """Keep the one-sided replay distinct from independent section sizing and solid checks."""
    file = HERE / 'variable-difference.csv'
    with file.open(newline='') as source:
        rows = list(csv.DictReader(source))
    keys = [(hex(seed), str(i)) for seed in (0x5EED031, 0x5EED032) for i in range(1024)]
    widths = Counter((r['native'+k], r['solved'+k]) for r in rows for k in ('0', '1'))
    if ([(r['seed'], r['id']) for r in rows] != keys or
            sum(int(r['forward']) for r in rows) != 322 or
            sum(int(r['backward']) for r in rows) != 160468 or
            any(int(r['mismatches']) for r in rows) or
            widths != {('5', '5'): 3028, ('6', '6'): 858, ('6', '5'): 157, ('5', '6'): 15,
                       ('', '5'): 31, ('', '6'): 7} or
            hashlib.sha256(file.read_bytes()).hexdigest() !=
            '98bb2f3c2403f69f42a1157bec34070cfa28fc7e0f1283b853f5afd323b06c5b'):
        raise ValueError('Changed one-sided tangent or section evidence')
    gains = set()
    counts = Counter()
    for group in ('sweeps', 'holdout'):
        with (HERE / f'variable-width-{group}.csv').open(newline='') as old, \
                (HERE / f'variable-difference-{group}.csv').open(newline='') as new:
            for i, (a, b) in enumerate(zip(csv.DictReader(old), csv.DictReader(new), strict=True)):
                if b['id'] != str(i) or any(a[k] != b[k] for k in
                        ('input', 'native', 'local', 'native_join', 'native_flip', 'native_back')):
                    raise ValueError(('Different sample or status', group, i))
                counts[b['result']] += 1
                if b['local'] != 'ok':
                    continue
                if float(b['join']) or int(b['local_flip']) or not 0. <= float(b['local_back']) <= 1.e-9:
                    raise ValueError(('Unsafe boundary fit', group, i))
                if b['result'] == 'within_tolerance':
                    if not all(0. <= float(b[k]) <= 1.e-7 for k in ('area_error', 'volume_error')):
                        raise ValueError(('Invalid mass classification', group, i))
                    counts['dense'] += all(0. <= float(b[k]) <= 1.e-7 for k in ('first', 'second'))
                    if a['result'] != b['result']:
                        gains.add((group, i))
                elif a['result'] == 'within_tolerance':
                    raise ValueError(('Boundary regression', group, i))
    if (counts != Counter(within_tolerance=1003, dense=1000, mass=904,
                          local_refused=105, native_refused=36) or
            gains != {('sweeps', 600), ('sweeps', 631), ('sweeps', 634),
                      ('holdout', 553), ('holdout', 608), ('holdout', 631)}):
        raise ValueError(('Changed boundary sweep', counts, gains))
    return 'reviewed-branch', 'bit-equal-samples', file.name


def check_variable_width():
    """Separate native-frame replay from errors caused by independently traced contacts."""
    file = HERE / 'variable-width.csv'
    with file.open(newline='') as stream:
        widths = list(csv.DictReader(stream))
    keys = [(hex(seed), str(i), str(edge)) for seed in (0x5EED031, 0x5EED032)
            for i in range(1024) for edge in range(2)]
    bands = [r for r in widths if r['native']]
    if ([(r['seed'], r['id'], r['edge']) for r in widths] != keys or
            len(bands) != 4058 or sum(int(r['stations']) for r in bands) != 220528 or
            any(r['native'] != r['replay'] for r in bands) or
            sum(r['native'] == r['solved'] for r in bands) != 3838 or
            hashlib.sha256(file.read_bytes()).hexdigest() !=
            'e1eb1bf23b8e3e2045c187474e14590819204abc13dd68dd531e7f4639ab5951'):
        raise ValueError('Changed cross-section evidence')
    counts = Counter()
    lost = set()
    for group in ('sweeps', 'holdout'):
        with (HERE / f'variable-growth-{group}.csv').open(newline='') as old, \
                (HERE / f'variable-width-{group}.csv').open(newline='') as new:
            rows = list(csv.DictReader(new))
            if len(rows) != 1024:
                raise ValueError('Incomplete contact sweep')
            for i, (a, b) in enumerate(zip(csv.DictReader(old), rows, strict=True)):
                if b['id'] != str(i) or any(a[k] != b[k] for k in
                        ('input', 'native', 'local', 'native_join', 'native_flip', 'native_back')):
                    raise ValueError(('Different sample or status', group, i))
                if b['local'] != 'ok':
                    counts['refused'] += 1
                    continue
                if float(b['join']) or int(b['local_flip']) or not 0. <= float(b['local_back']) <= 1.e-9:
                    raise ValueError(('Unsafe section fit', group, i))
                if b['result'] == 'within_tolerance':
                    if max(float(b[k]) for k in ('area_error', 'volume_error')) > 1.e-7:
                        raise ValueError(('Incorrect classification', group, i))
                    counts['passed'] += 1
                    counts['gained'] += a['result'] != b['result']
                    counts['dense'] += max(float(b[k]) for k in ('first', 'second')) <= 1.e-7
                elif a['result'] == 'within_tolerance':
                    lost.add((group, i))
    if (counts != Counter(passed=997, gained=68, dense=994, refused=105) or
            lost != {('sweeps', 600), ('sweeps', 631), ('sweeps', 634),
                     ('holdout', 553), ('holdout', 608), ('holdout', 631)}):
        raise ValueError(('Changed section sweep', counts, lost))
    return 'reviewed-branch', 'bit-equal-samples', file.name


def check_variable_growth():
    """Audit native retry decisions separately from independently solved bodies."""
    file = HERE / 'variable-growth.csv'
    with file.open(newline='') as stream:
        steps = list(csv.DictReader(stream))
    keys = [(hex(seed), str(i)) for seed in (0x5EED031, 0x5EED032) for i in range(1024)]
    if ([(r['seed'], r['id']) for r in steps] != keys or
            sum(int(r['growth']) for r in steps) != 293537 or
            sum(int(r['retries']) for r in steps) != 70896 or
            sum(int(r['rounded']) for r in steps) != 417 or
            any(r['step_errors'] != '0' or r['decision_errors'] != '0' for r in steps) or
            hashlib.sha256(file.read_bytes()).hexdigest() !=
            'dff050bd337871f5e7651a2bf598dff995e37f1ec042d18941982e11cab5358d'):
        raise ValueError('Changed growth decisions')

    with (HERE / 'variable-growth-fold.csv').open(newline='') as stream:
        folds = {(r['seed'], r['id']): r for r in csv.DictReader(stream)}
    if len(folds) != 11:
        raise ValueError('Missing rejected pole evidence')
    counts = Counter()
    for seed, group in (('0x5EED031', 'sweeps'), ('0x5EED032', 'holdout')):
        with (HERE / f'variable-bidirectional-{group}.csv').open(newline='') as old, \
                (HERE / f'variable-growth-{group}.csv').open(newline='') as new:
            rows = list(csv.DictReader(new))
            if len(rows) != 1024:
                raise ValueError('Incomplete split sweep')
            for i, (a, b) in enumerate(zip(csv.DictReader(old), rows, strict=True)):
                key = seed, str(i)
                if b['id'] != key[1] or any(a[k] != b[k] for k in ('input', 'native')):
                    raise ValueError(('Different sweep', key))
                if a['result'] == 'within_tolerance' and a['result'] != b['result']:
                    raise ValueError(('Growth regression', key))
                if b['native'] == 'ok' and not b['native_flip']:
                    raise ValueError(('Missing reference grid', key))
                if b['local'] == 'refused':
                    counts['refused'] += 1
                    if a['local'] == 'ok':
                        pole = folds.pop(key)
                        if (not float(pole['x']) < 0. < float(pole['previous']) or
                                any(b[k] != pole[k] for k in ('native', 'native_flip', 'native_back'))):
                            raise ValueError(('Changed axial guard', key))
                        if b['native'] == 'invalid-manifold':
                            counts['invalid'] += 1
                        elif int(b['native_flip']) > 0 and float(b['native_back']) > 1.e-9:
                            counts['folded'] += 1
                    continue
                if (b['local'] != 'ok' or float(b['join']) != 0. or int(b['local_flip']) or
                        not 0. <= float(b['local_back']) <= 1.e-9):
                    raise ValueError(('Unsafe growth result', key))
                if b['result'] == 'within_tolerance':
                    if max(float(b[k]) for k in ('area_error', 'volume_error')) > 1.e-7:
                        raise ValueError(('Incorrect mass classification', key))
                    counts['passed'] += 1
                    counts['dense'] += max(float(b[k]) for k in ('first', 'second')) <= 1.e-7
    if folds or counts != Counter(refused=105, invalid=2, folded=9, passed=935, dense=932):
        raise ValueError(('Changed sweep or rejection evidence', counts))
    return 'reviewed-branch', 'bit-equal-samples', file.name


def check_variable_reverse():
    """Check every native call, retaining cases which never entered the reversal branch."""
    file = HERE / 'variable-reverse.csv'
    with file.open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    ids = [(hex(seed), str(i)) for seed in (0x5EED031, 0x5EED032) for i in range(1024)]
    if ([(r['seed'], r['id']) for r in rows] != ids or
            sum(int(r['calls']) for r in rows) != 3840 or
            sum(int(r['parameters']) for r in rows) != 41102 or
            sum(int(r['translation_differences']) for r in rows) != 337 or
            any(r['mismatches'] != '0' for r in rows) or
            hashlib.sha256(file.read_bytes()).hexdigest() !=
            '52f6e5050e36257ed27602ac58257f6e22e82c2887b446a724c425dd2001fa4c'):
        raise ValueError('Changed parameter reversal evidence')
    return 'reviewed-branch', 'bit-equal-samples', file.name


def check_variable_rails():
    """Require full case accounting and reconstruct the two handle errors."""
    file = HERE / 'variable-rails.csv'
    with file.open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    expected = {(seed, str(i), str(j)) for seed in ('0x5EED031', '0x5EED032')
                for i in range(1024) for j in range(2)}
    paired = clipped = old = new = fixed = 0
    for row in rows:
        expected.remove((row['seed'], row['id'], row['band']))
        if not row['native_count']:
            continue
        paired += 1
        shared = float(row['radius']) - float(row['span']) / 3. * float(row['dx'])
        before = max(abs(float(row['native_handle_' + k]) - shared) for k in 'xy')
        after = max(abs(float(row['native_handle_' + k]) - float(row['handle_' + k])) for k in 'xy')
        if (before != float(row['shared_error']) or after != float(row['independent_error']) or
                before <= 1.e-7 < after):
            raise ValueError(('Changed incoming rail error', row))
        old += before <= 1.e-7
        new += after <= 1.e-7
        if row['dx'] != row['dy']:
            clipped += 1
            fixed += after <= 1.e-7
    if (expected or (paired, clipped, old, new, fixed) != (4058, 53, 3562, 3612, 50) or
            hashlib.sha256(file.read_bytes()).hexdigest() !=
            'a9f4e39a2cf5a9743eb08d5dd6ed0a25d2d247c240e55557937774dfe7ebe074'):
        raise ValueError('Changed terminal rail evidence')
    return 'partial', 'different', 'variable-rails.csv'


def check_variable_skin():
    """Count only captured stages, including incomplete two-band native operations."""
    file = HERE / 'variable-skin.csv'
    with file.open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    bands = Counter((r['seed'], r['id']) for r in rows)
    flags = ('insert_equal', 'basis_equal', 'removal_equal', 'poles_equal')
    if (Counter(bands.values()) != {1: 38, 2: 2010} or
            sum(int(r['poles']) for r in rows) != 3401713 or
            any(r[k] != '1' for r in rows for k in flags) or
            hashlib.sha256(file.read_bytes()).hexdigest() !=
            '41143c9c499273e05eff2cd27d6e78b194a6c952a208549c1d2deb4f24975eaf'):
        raise ValueError('Changed skin insertion or removal evidence')
    return 'reviewed-branch', 'bit-equal-samples', 'variable-skin.csv'


def check_projected_bands():
    """Keep mass acceptance separate from dense shape agreement and safety refusals."""
    def read(file):
        with (HERE / file).open(newline='') as stream:
            return list(csv.DictReader(stream))

    gaps = read('variable-gap.csv')
    totals = Counter()
    worst = 0.
    for a, b in zip(read('variable-iso.csv'), gaps, strict=True):
        values = {key: int(value) for key, value in b.items()
                  if key not in ('seed', 'id', 'max_edge_error')}
        error = float(b['max_edge_error'])
        if (any(a[k] != b[k] for k in ('seed', 'id', 'runs', 'invalid')) or
                min(values.values()) < 0 or not math.isfinite(error) or error < 0. or
                values['refused'] != int(a['refused']) + int(a['shortfall']) or
                values['runs'] != sum(values[k] for k in
                                      ('invalid', 'refused', 'missing', 'multiple', 'compared')) or
                max(values[k] for k in ('normal_bits', 'lateral_bits', 'edge_bits', 'adjusted')) >
                values['compared'] or (error == 0.) != (values['edge_bits'] == values['compared'])):
            raise ValueError(('Inconsistent drop distances', b))
        totals.update(values)
        worst = max(worst, error)
    if (totals != Counter(runs=32418, invalid=702, refused=301, missing=5, multiple=5,
                          compared=31405, normal_bits=29167, lateral_bits=31285,
                          edge_bits=31144, adjusted=6151) or worst != 5.070007185348918e-15):
        raise ValueError(('Changed drop distances', totals, worst))

    holdout = read('variable-projected-holdout.csv')
    changes = read('variable-gap-changes.csv')
    if [r['id'] for r in changes] != ['844', '861']:
        raise ValueError('Expected both changed area measurements')
    for row in changes:
        current = holdout[int(row['id'])]
        if (row['seed'] != '0x5EED032' or row['area_error'] != current['area_error'] or
                float(row['area_error']) - float(row['previous_area_error']) != float(row['delta'])):
            raise ValueError(('Changed area measurement', row))

    cross = read('variable-cap-cross.csv')
    expected = {(str(index), side, support, curve)
                for index in (888, 885, 856, 721) for side in ('bottom', 'top')
                for support in ('smlib', 'local') for curve in ('smlib', 'local')}
    for row in cross:
        key = tuple(row[k] for k in ('id', 'side', 'support', 'edge'))
        expected.remove(key)
        normal, lateral, initial, second = map(float, (
            row['normal'], row['lateral'], row['initial'], row['computed_second']))
        if (not all(math.isfinite(x) and x >= 0. for x in (normal, lateral, second)) or
                row['branch'] != 'flush' or initial != 4.e-5 or
                second != max(initial, 2. * math.sqrt(normal * normal + lateral * lateral)) or
                not float(row['u_min']) <= float(row['first_u']) <= float(row['u_max'])):
            raise ValueError(('Invalid cap projection', row))
        if key[2:] == ('smlib', 'smlib') and second != float(row['native_second']):
            raise ValueError(('Cap tolerance differs from the second drop', row))
        if key[:2] == ('888', 'bottom') and int(row['u_knots']) != (168 if key[2] == 'smlib' else 170):
            raise ValueError(('Changed support at the open loop', row))
        if key == ('721', 'bottom', 'smlib', 'smlib') and not lateral < initial < normal:
            raise ValueError('Lost normal-distance regression')
    if expected:
        raise ValueError(('Missing cap combinations', expected))

    for a, b in zip(read('variable-iso.csv'), read('variable-tolerance.csv'), strict=True):
        if (any(a[k] != b[k] for k in ('seed', 'id', 'runs', 'invalid')) or
                int(b['equal']) != int(a['runs']) - int(a['invalid']) or
                b['different'] != '0' or b['refused'] != '0'):
            raise ValueError(('Projection tolerance mismatch', b))
    for name, count, strict, refused, sample in (
            ('sweeps', 500, 498, 31, 885), ('holdout', 450, 449, 36, 856)):
        rows = read(f'variable-projected-{name}.csv')
        previous = read(f'variable-cap-{name}.csv')
        passed = dense = rejected = 0
        for old, new in zip(previous, rows, strict=True):
            if any(new[k] != old[k] for k in ('id', 'group', 'input', 'native')):
                raise ValueError(('Changed projected case', new))
            if old['result'] == 'within_tolerance' and new['result'] != old['result']:
                raise ValueError(('Projected regression', new))
            if new['local'] == 'refused' and new['result'] == 'local_refused':
                rejected += 1
                continue
            if (new['local'] != 'ok' or float(new['join']) != 0. or int(new['local_flip']) or
                    not 0. <= float(new['local_back']) <= 1.e-9):
                raise ValueError(('Unsafe projected result', new))
            if new['native'] != 'ok':
                if new['result'] != 'native_' + new['native']:
                    raise ValueError(('Changed native status', new))
                continue
            values = [float(new[k]) for k in ('area_error', 'volume_error', 'first', 'second',
                                               'rail', 'max_vertex')]
            if not all(math.isfinite(x) and x >= 0. for x in values) or values[-1] > 1.e-8:
                raise ValueError(('Invalid projected metric', new))
            matches = max(values[:2]) <= 1.e-7
            if new['result'] != ('within_tolerance' if matches else 'mass'):
                raise ValueError(('Incorrect projected verdict', new))
            passed += matches
            dense += matches and max(values[2:4]) <= 1.e-7
        if ((len(rows), passed, dense, rejected) != (1024, count, strict, refused) or
                rows[sample]['result'] != 'within_tolerance' or
                (name == 'holdout' and rows[888]['local'] != 'refused')):
            raise ValueError(('Changed projected sweep', name, passed, dense, rejected))

    data = read('variable-projected-mass.csv')
    if len(data) != 15 or (data[-1]['id'], data[-1]['group']) != ('888', 'refused'):
        raise ValueError('Missing open-loop sample')
    for r in data[:-1]:
        for key in ('area', 'volume'):
            error = float(r['local_' + key]) - float(r['native_' + key])
            if error != float(r['delta_' + key]) or (r['group'] == 'total' and abs(error) > 1.e-7):
                raise ValueError(('Projected mass', r))
    return 'reviewed-branch', 'bit-equal-samples', 'variable-tolerance.csv'


def check_variable_iso():
    """Keep independent single-side results and paired seam results separate."""
    probe = runpy.run_path(str(HERE / 'variable-iso.py'))
    with (HERE / 'variable-iso.csv').open() as stream:
        reader = csv.reader(stream)
        if next(reader) != ['seed', 'id', 'native', *probe['FIELDS']]:
            raise ValueError('Changed iso fields')
        rows = [[r[0], int(r[1]), r[2], *map(int, r[3:])] for r in reader]
    with (HERE / 'variable-iso-seams.csv').open() as stream:
        reader = csv.reader(stream)
        next(reader)
        seams = list(reader)
    probe['validate'](rows, seams)
    for row in seams:
        v = list(map(float, row[3:]))
        if (len(v) != 20 or not all(map(math.isfinite, v)) or v[2] != v[6] or v[12] != v[16] or
                v[2] != 0. or v[12] <= 0. or v[3] != v[13] or v[7] <= v[3] or v[17] <= v[13]):
            raise ValueError(('Invalid second projection', row))
    return {
        'Detail::DropIso::Find': ('partial', 'different', 'variable-iso.csv'),
        'Detail::DropIso::Opposite': ('partial', 'bit-equal-samples', 'variable-iso-seams.csv'),
        'Detail::DropLoop::Orient': ('partial', 'different', 'variable-iso.csv'),
    }


def check_variable_schedule():
    """Require every independently generated trial and the complete UV spline on safe inputs."""
    def read(name):
        with (HERE / name).open(newline='') as stream:
            return list(csv.DictReader(stream))

    totals = Counter()
    for r, f, a, d in zip(read('variable-schedule.csv'), read('variable-frame.csv'),
                          read('variable-accuracy.csv'), read('variable-drop.csv'), strict=True):
        if (any(r[k] != ref[k] for ref in (f, a, d) for k in ('seed', 'id', 'native')) or
                r['nets'] != f['nets'] or r['trials'] != f['tested'] or r['invalid_trials'] != f['invalid'] or
                r['curves'] != d['curves'] or r['tests'] != a['tested'] or r['invalid_tests'] != a['invalid']):
            raise ValueError(('Drop coverage changed', r))
        v = {k: int(n) for k, n in r.items() if k not in ('seed', 'id', 'native')}
        if (min(v.values()) < 0 or v['invalid_curves'] > v['invalid'] or
                v['interval_bits'] != v['step_bits'] or v['step_bits'] + v['invalid_trials'] != v['trials'] or
                v['span_bits'] != v['accuracy_bits'] or v['span_bits'] + v['invalid_tests'] != v['tests'] or
                v['curves'] != v['curve_bits'] + v['shortfall'] + v['invalid_curves'] or
                v['nets'] != v['invalid'] + v['both_refused'] + v['shortfall'] + v['curve_bits'] or
                v['shortfall'] != (2 if (r['seed'], r['id']) == ('0x5EED031', '796') else 0)):
            raise ValueError(('Projection chain mismatch', r))
        if (r['seed'], r['id']) == ('0x5EED031', '885') and (
                v['step_bits'], v['accuracy_bits'], v['curve_bits'], v['curve_fields']) != (48, 48, 4, 764):
            raise ValueError(('885 trim regression', r))
        totals.update(v)
    if totals != dict(nets=8826, trials=97112, tests=96673, curves=8490, invalid=279,
                      invalid_curves=242, invalid_trials=2587, invalid_tests=2550, interval_bits=94525,
                      step_bits=94525, span_bits=94123, accuracy_bits=94123, splits=73,
                      both_refused=299, shortfall=2, curve_bits=8246, curve_fields=1485211):
        raise ValueError(('Schedule totals', totals))
    failures = read('variable-schedule-short.csv')
    if [(r['seed'], r['id'], r['net'], r['test']) for r in failures] != [
            ('0x5EED031', '796', '2', '28'), ('0x5EED031', '796', '3', '15')]:
        raise ValueError('Changed short-span overrides')
    for r, fraction, error in zip(failures, (.25, .5), (6.299037944479506e-05, .00010744692792858052), strict=True):
        if (r['reason'] != 'normal' or float(r['fraction']) != fraction or float(r['failed_error']) != error
                or not error > float(r['tolerance']) or float(r['tolerance']) != 4.e-5):
            raise ValueError(('Changed rejected probe', r))
        if float(r['accepted']) or not 0 < float(r['end_t']) - float(r['start_t']) < (
                float(r['high']) - float(r['low'])) / 8000.:
            raise ValueError(('Short-span evidence', r))
    return ('partial', 'different', 'variable-schedule.csv')


def check_variable_origins():
    """Require every valid start to match every recorded stage, including the grid branch."""
    totals = Counter()
    with (HERE / 'variable-origin.csv').open() as starts, (HERE / 'variable-next.csv').open() as steps:
        for row, ref in zip(csv.DictReader(starts), csv.DictReader(steps), strict=True):
            if any(row[k] != ref[k] for k in ('seed', 'id', 'native', 'nets')):
                raise ValueError(('Projection start coverage', row))
            tested = int(row['nets']) - int(row['invalid'])
            if (not 0 <= tested <= int(row['nets']) <= int(row['calls']) or
                    not 0 <= int(row['grids']) <= int(row['nets']) or
                    int(row['refused']) or float(row['max_uv']) != 0. or
                    any(int(row[k + '_bits']) != tested for k in
                        ('branch', 'polygon', 'rough', 'refine', 'local', 'global', 'first', 'all'))):
                raise ValueError(('Projection start mismatch', row))
            if (row['seed'], row['id']) == ('0x5EED031', '885') and (tested, row['grids']) != (4, '0'):
                raise ValueError(('Changed 885 starts', row))
            totals.update({k: int(row[k]) for k in ('calls', 'nets', 'grids', 'invalid', 'all_bits')})
    if totals != dict(calls=32413, nets=8826, grids=244, invalid=279, all_bits=8547):
        raise ValueError(('Unexpected start totals', totals))
    return {key: ('partial', 'different', 'variable-origin.csv') for key in
            ('Detail::DropOrigin::Find', 'Detail::DropWalk::BeginProjected')}


def check_variable_frames():
    """Validate propagated state separately from native-fed endpoint tests."""
    def read(name):
        with (HERE / name).open(newline='') as stream:
            return list(csv.DictReader(stream))

    totals = Counter()
    for frame, ref in zip(read('variable-frame.csv'), read('variable-next.csv'), strict=True):
        if any(frame[k] != ref[k] for k in ('seed', 'id', 'native', 'nets', 'tested', 'invalid')):
            raise ValueError(('Changed trial sequence', frame))
        count = int(frame['tested']) - int(frame['invalid'])
        stale = 6 if (frame['seed'], frame['id']) == ('0x5EED031', '796') else 0
        if (not 0 <= int(frame['restored']) <= int(frame['carried']) <= count or
                any(int(frame[k]) != count for k in
                    ('sides', 'start', 'velocity', 'jet', 'prediction', 'solution')) or
                any(int(frame[k]) != count - stale for k in ('point', 'normal', 'all_bits')) or
                any(float(frame[k]) != 0. for k in ('max_prediction', 'max_solution'))):
            raise ValueError(('Projection propagation mismatch', frame))
        totals.update({k: int(frame[k]) for k in ('carried', 'restored', 'sides', 'all_bits')})
        if (frame['seed'], frame['id']) == ('0x5EED031', '885') and (
                int(frame['carried']), count, int(frame['invalid'])) != (44, 48, 0):
            raise ValueError(('Changed 885 carry count', frame))
    if totals != Counter(carried=85975, restored=189, sides=94525, all_bits=94519):
        raise ValueError(('Projection propagation coverage', totals))

    evidence = read('variable-frame-restore.csv')
    sources = [(5, 4), (11, 10), (12, 10), (35, 34), (36, 34), (37, 36)]
    for record, (trial, source) in zip(evidence, sources, strict=True):
        if ((record['seed'], record['id']) != ('0x5EED031', '796') or
                (int(record['ordinal']), int(record['source_ordinal'])) != (trial, source) or
                not float(record['source_t']) < float(record['start'])):
            raise ValueError(('Unexpected midpoint restore', record))
        for axes in (('x', 'y', 'z'), ('nx', 'ny', 'nz')):
            points = [tuple(float(record[side + '_' + k]) for k in axes) for side in ('native', 'local')]
            if points[0] == points[1] or not all(math.isfinite(v) for p in points for v in p):
                raise ValueError(('Missing restored property difference', record))

    return {'Detail::DropJet::LowerSide': ('reviewed-branch', 'bit-equal-samples', 'variable-frame.csv'),
            'Detail::DropWalk::Trial': ('partial', 'different', 'variable-frame.csv'),
            'Detail::DropWalk::Accept': ('partial', 'different', 'variable-frame-restore.csv')}


def check_variable_velocity():
    """Cross-check tangent, vector and span decisions against the original model sequence."""
    def read(name):
        with (HERE / ('variable-' + name + '.csv')).open(newline='') as stream:
            return list(csv.DictReader(stream))

    sides = read('next-885')
    changes = {}
    for i, row in enumerate(sides):
        upper, lower = row['upper_u_equal'], row['lower_u_equal']
        if (int(row['ordinal']) != i or row['from_left_u'] not in ('0', '1') or
                (upper if row['from_left_u'] == '1' else lower) != '1'):
            raise ValueError(('Unexpected 885 derivative comparison', row))
        if upper != lower:
            changes[i] = row['from_left_u']
    if len(sides) != 48 or changes != {0: '0', 12: '1', 24: '0', 36: '1'}:
        raise ValueError(('Changed 885 knot sides', changes))

    steps = Counter()
    for step, before, span in zip(read('next'), read('next-rational'), read('accuracy'), strict=True):
        for name in ('seed', 'id', 'native'):
            if step[name] != before[name] or step[name] != span[name]:
                raise ValueError(('Unexpected endpoint model', step))
        if (step['nets'] != span['curves'] or bool(int(step['invalid'])) != bool(int(span['invalid'])) or
                any(step[k] != before[k] for k in ('nets', 'tested', 'invalid', 'seed_bits')) or
                any(int(step[k]) for k in ('refused', 'rational')) or
                any(float(step[k]) != 0. for k in ('max_seed', 'max_uv')) or
                any(int(step[k]) != int(step['tested']) - int(step['invalid'])
                    for k in ('seed_bits', 'uv_bits', 'both_bits'))):
            raise ValueError(('Changed local minimum', step))
        steps.update({k: int(step[k]) for k in ('nets', 'tested', 'invalid', 'both_bits')})
        steps['default_jet_bits'] += int(step['default_jet_bits'])
        steps['rational_bits'] += int(before['both_bits'])
        if (step['seed'], step['id']) == ('0x5EED031', '885'):
            if (before['both_bits'], step['both_bits']) != ('16', '48'):
                raise ValueError(('Changed 885 projection replay', step))
    if steps != Counter(nets=8826, tested=97112, invalid=2587, both_bits=94525, rational_bits=41774,
                        default_jet_bits=91038):
        raise ValueError(('Changed endpoint coverage', steps))

    totals = Counter()
    rejected = {}
    for model, jet, span in zip(read('drop'), read('velocity'), read('accuracy'), strict=True):
        for name in ('seed', 'id', 'native'):
            if model[name] != jet[name] or model[name] != span[name]:
                raise ValueError(('Unexpected projection model', model))
        if any(jet[name] != jet['calls'] for name in ('direct_bits', 'tangent_bits', 'velocity_bits')):
            raise ValueError(('Projection tangent mismatch', jet))
        if (int(span['tested']) != int(span['equal']) + int(span['invalid']) or
                span['decisions'] != span['equal'] or span['invalid_accepted'] != span['invalid'] or
                any(float(span[k]) != 0 for k in ('offset', 'parameter', 'deviation', 'refused'))):
            raise ValueError(('Unexpected span discrepancy', span))
        if int(span['invalid']):
            rejected[span['seed'], span['id']] = int(span['curves'])
        totals.update({k: int(jet[k]) for k in ('calls', 'poles', 'offsets')})
        totals.update({k: int(span[k]) for k in ('curves', 'tested', 'accepted', 'invalid', 'equal')})
    if totals != Counter(calls=138351, poles=512, offsets=112648, curves=8826, tested=96673,
                         accepted=96598, invalid=2550, equal=94123):
        raise ValueError(('Changed projection coverage', totals))

    seen = set()
    for row in read('accuracy-invalid'):
        key = row['seed'], row['id']
        index = int(row['curve'])
        if (not 1 <= index <= rejected[key] or row['axis'] != 'u' or int(row['index']) < 0 or
                not float(row['left']) > float(row['right']) or len(row['sha256']) != 64 or
                (key, index) in seen):
            raise ValueError(('Unexpected knot rejection', row))
        seen.add((key, index))
    if len(seen) != 279 or len(rejected) != 151 or {k for k, _ in seen} != set(rejected):
        raise ValueError('Missing reversed knot evidence')

    branches = Counter()
    for row in read('velocity-vectors'):
        if row['result'] != 'equal':
            raise ValueError(('Vector projection mismatch', row))
        branches[row['native_branch']] += int(row['cases'])
    if branches != Counter(collapsed=6245, plane=7051, direct=6157, refused=5141):
        raise ValueError(('Incomplete vector branches', branches))
    equal = ('reviewed-branch', 'bit-equal-samples', 'variable-velocity.csv')
    return {'Detail::DropJet::OffsetTangents': equal, 'Detail::DropJet::Velocity': equal,
            'Detail::DropStep::Solve': ('partial', 'different', 'variable-next.csv'),
            'Detail::DropAccuracy::Test': ('partial', 'different', 'variable-accuracy.csv')}


def check_variable_drops():
    """Audit the regular UV spans and isolate chord and trim corrections on the same faces."""
    def read(name):
        with (HERE / name).open(newline='') as stream:
            return list(csv.DictReader(stream))

    bands = iter(read('variable-band-mass.csv'))
    drops = iter(read('variable-drop.csv'))
    targets = read('variable-cap-mass.csv')
    labels = ('bottom', 'top', 'bands', 'walls', 'total', 'first_before_close', 'second_before_close')
    focus = {}
    for j, key in enumerate((('0x5EED031', '885'), ('0x5EED032', '856'), ('0x5EED032', '888'))):
        group = targets[j * 7:j * 7 + 7]
        if [(r['seed'], r['id'], r['group']) for r in group] != [(*key, name) for name in labels]:
            raise ValueError(('Unexpected face order', key))
        for prop in ('area', 'volume'):
            delta = [float(r['local_' + prop]) - float(r['native_' + prop]) for r in group]
            if (delta != [float(r['delta_' + prop]) for r in group] or
                    not abs(sum(delta[:4]) - delta[4]) < 1.e-8 or
                    not max(abs(delta[i]) for i in (0, 1, 3)) < 1.e-8):
                raise ValueError(('Unexpected signed mass change', prop, key))
            if prop == 'volume' and not 2.e-4 < delta[2] - sum(delta[5:]) < 6.e-4:
                raise ValueError(('Review closure contribution', key))
        focus[key] = group

    for seed, source, expected in [
            ('0x5EED031', 'variable-cap-sweeps.csv', (4212, 47474, 758442, 565, 1942, 60, 887, 332)),
            ('0x5EED032', 'variable-cap-holdout.csv', (4278, 47932, 766038, 629, 1948, 66, 875, 333))]:
        counts = Counter()
        for index, case in zip(range(1024), read(source), strict=True):
            row = next(drops)
            key = (seed, str(index))
            if (tuple(row[k] for k in ('seed', 'id', 'native')) != (*key, case['native']) or
                    row['curves'] != row['bit_equal'] or row['local_refused'] != '0' or
                    float(row['max_delta']) != 0. or
                    int(row['fields']) != 11 * int(row['curves']) + 15 * int(row['spans'])):
                raise ValueError(('Dropped spline mismatch', key))
            for name in ('curves', 'spans', 'fields', 'unflushed_spans'):
                counts[name] += int(row[name])
            for face in (('0', '1') if case['native'] == 'ok' else ('',)):
                r = next(bands)
                if tuple(r[k] for k in ('seed', 'id', 'native', 'face')) != (*key, case['native'], face):
                    raise ValueError(('Band input mismatch', key))
                if not face:
                    if r['result'] != 'unpaired' or any(list(r.values())[5:]):
                        raise ValueError(('Invalid native body produced face data', key))
                    continue
                for name in ('area', 'volume', 'gap', 'gap_ratio', 'max_u_shift'):
                    if not math.isfinite(float(r[name])):
                        raise ValueError(('Nonfinite UV data', key, name))
                if float(r['gap_ratio']) > 1.:
                    if r['result'] != 'refused' or any(v for k, v in r.items() if k.endswith('_delta')):
                        raise ValueError(('Open UV boundary accepted', key))
                    counts['refused'] += 1
                    continue
                if r['result'] != 'equal' or any(float(r[k + '_delta']) != 0. for k in ('area', 'volume')):
                    raise ValueError(('Band integral mismatch', key, face))
                counts['equal'] += 1
                for prop in ('area', 'volume'):
                    change = float(r['chord_' + prop + '_delta'])
                    if not math.isfinite(change):
                        raise ValueError(('Nonfinite chord experiment', key, face))
                    counts[prop] += abs(change) > 1.e-7
                    if key in focus:
                        raw = focus[key][5 + int(face)]
                        if (float(r[prop]) != float(raw['native_' + prop]) or
                                (key[1] == '885' and abs(float(raw['delta_' + prop]) - change) > 1.e-8)):
                            raise ValueError(('Inspect terminal trim contribution', key, face, prop))
        names = ('curves', 'spans', 'fields', 'unflushed_spans', 'equal', 'refused', 'area', 'volume')
        if tuple(counts[k] for k in names) != expected:
            raise ValueError(('Unexpected UV coverage', seed, counts))
    if len(targets) != 21 or next(drops, None) is not None or next(bands, None) is not None:
        raise ValueError('Extra UV evidence')
    return 'reviewed-branch', 'bit-equal-samples', 'variable-drop.csv'


def check_cap_march():
    """Cross-check every independent march against native cap topology and the original sweep."""
    def read(name):
        with (HERE / name).open(newline='') as stream:
            return list(csv.DictReader(stream))

    caps = {(r['seed'], r['id'], r['cap']) for r in read('variable-caps.csv') if r['edges'] == '5'}
    records = iter(read('variable-cap-march.csv'))
    totals = Counter()
    for seed, base, trial in [('0x5EED031', 'variable-sweeps.csv', 'variable-cap-sweeps.csv'),
                              ('0x5EED032', 'variable-sweep-holdout.csv', 'variable-cap-holdout.csv')]:
        for i, old, new in zip(range(1024), read(base), read(trial), strict=True):
            key = (seed, str(i))
            if new['id'] != str(i) or any(new[k] != old[k] for k in old
                                         if k not in ('result', 'area_error', 'volume_error')):
                raise ValueError(('Changed sweep input, topology or support', key))
            ends = ['']
            if new['local'] == new['native'] == 'ok':
                ends = [cap for cap in ('bottom', 'top') if (*key, cap) in caps]
                area, volume = float(new['area_error']), float(new['volume_error'])
                if (not 0 <= area < math.inf or not 0 <= volume < math.inf or
                        abs(volume - float(old['volume_error'])) > 1.e-12 or not ends):
                    raise ValueError(('Unexpected mass change', key))
                expected = 'within_tolerance' if max(area, volume) <= 1.e-7 else 'mass'
                if new['result'] != expected:
                    raise ValueError(('Incorrect mass result', key))
                totals['improved'] += area < float(old['area_error'])
                totals['worse'] += area > float(old['area_error'])
                totals['area'] += area <= 1.e-7
                totals['both'] += max(area, volume) <= 1.e-7
            elif new['result'] != old['result']:
                raise ValueError(('Changed refusal', key))
            for end in ends:
                r = next(records)
                if tuple(r[k] for k in ('seed', 'id', 'cap', 'local', 'native')) != (
                        *key, end, new['local'], new['native']):
                    raise ValueError(('Wrong terminal', key))
                deltas = [r[k] for k in ('parameter', 'position', 'tangent', 'v', 'dv', 'deviation')]
                status = 'unpaired'
                if end:
                    a, b = int(r['native_count']), int(r['local_count'])
                    if min(a, b) < 2:
                        raise ValueError(('Incomplete crossing', key))
                    status = 'count'
                    if a == b:
                        values = list(map(float, deltas))
                        if not all(0 <= x < math.inf for x in values):
                            raise ValueError(('Bad station data', key))
                        status = 'within' if max(values) <= 1.e-7 else 'different'
                    if float(new['first' if end == 'bottom' else 'second']) <= 1.e-7:
                        if status != 'within':
                            raise ValueError(('March regressed on matching section', key))
                        totals['adjacent'] += 1
                    if max(float(new[k]) for k in ('first', 'second')) <= 1.e-7:
                        if status != 'within':
                            raise ValueError(('March regressed on matching supports', key))
                        totals['matching'] += 1
                if (status != r['result'] or (status in ('count', 'unpaired') and any(deltas)) or
                        (i == 885 and status != 'within')):
                    raise ValueError(('Incorrect station result', key, end))
                totals[status] += 1
    if next(records, None) is not None or totals != Counter(
            within=2752, different=514, count=492, unpaired=41, matching=1858, adjacent=2650,
            improved=1116, worse=891, area=348, both=39):
        raise ValueError(('Review independent terminal coverage', totals))
    return 'partial', 'different', 'variable-cap-march.csv'


def measured():
    result = {'DivideBody': check_division()}
    result['IntersectionTrace::Build'] = check_intersection_traces()
    result['Detail::VariableCap'] = check_cap_march()
    result.update(check_variable_velocity())
    result.update(check_variable_iso())
    result['Detail::SampleGap'] = ('partial', 'different', 'variable-gap.csv')
    check_variable_through()
    check_variable_limits()
    check_variable_closure()
    result['Detail::VariableThroughStep'] = check_variable_step()
    result.update(check_variable_shrink())
    result['Detail::VariableDifference'] = check_variable_difference()
    result['Detail::VariableSections::IncludeContacts'] = check_variable_width()
    result['Detail::RetryVariableStep'] = check_variable_growth()
    result['Detail::ReverseVariableTrace'] = check_variable_reverse()
    result['Detail::VariableStation::RailControl'] = check_variable_rails()
    result['Detail::VariableInsertions'] = check_variable_skin()
    result['Detail::DropSchedule::Tolerance'] = check_projected_bands()
    result['Detail::DropSchedule::Project'] = check_variable_schedule()
    result.update(check_variable_origins())
    result.update(check_variable_frames())
    result['Detail::DropSpan::Join'] = check_variable_drops()
    result.update(check_operations())
    result.update(check_rounds())
    result.update(check_radius_laws())
    result.update(check_placements())
    result.update(check_sheet_edits())
    result.update(check_sewing())
    result.update(check_swept_sheets())
    result.update(check_rotations())
    result.update(check_lofts())
    result.update(check_sheet_cuts())
    result.update(check_vertex_chamfers())
    result.update(check_paired_radii())
    result.update(check_mitres())
    result.update(check_mitre_mass())
    result.update(check_mitre_trace())
    result.update(check_path_sheets())
    result.update(check_edge_patches())
    result.update(check_planar_edits())
    result.update(check_face_edits())
    result.update(check_merge_faces())
    result.update(check_chains())
    result.update(check_rails())
    result.update(check_rim_integrals())
    result.update(check_face_properties())
    result.update(check_rim_shell())
    raw = (RESULTS / 'axes.json').read_bytes()
    axes = json.loads(raw)
    if (hashlib.sha256(raw).hexdigest() !=
            '2c02314970cdc9b8d0dda65bdd9c2b4aad15dc6d3a7297f55cdab8b81d18b1b6' or
            axes['count'] != 100000 or axes['coaxial_true'] != 66362 or
            axes['replays'] != 2 or axes['bit_equal'] != axes['values']):
        raise ValueError('changed axis comparison evidence')
    result['AreCoaxial'] = ('reviewed-branch', 'bit-equal-samples', 'axes.json')
    raw = (RESULTS / 'refit.json').read_bytes()
    fit = json.loads(raw)
    if (hashlib.sha256(raw).hexdigest() !=
            '5e8f99c180ef9b887ce34b5b45800feeb23ae03d01e1d9a5aa885365de5de721' or
            fit['count'] != 4096 or fit['smlib_equal'] != fit['count'] or
            fit['poles'] != 199329 or fit['replays'] != 2 or
            fit['rust_equal'] != fit['count'] - fit['two_pole'] or
            fit['rust_bounds_equal'] != fit['rust_equal']):
        raise ValueError('changed polynomial fitting evidence')
    result['Detail::RefitNet'] = ('composed', 'bit-equal-samples', 'refit.json')
    for filename, digest, count, faces, edges in (
        ("planar.json", "2f9168aa75466a72c9c18332059c824a6457aa30c3a019b0f07e4b08bd8add9a", 4096, 5326, 34030),
        ("planar-stress.json", "6e33e515a40300e5a1ff55c25ee5b75c1b4f24cc294f0fb5bced4bd4906989f2", 10000, 13000, 83102),
    ):
        data = (RESULTS / filename).read_bytes()
        report = json.loads(data)
        stats = report["stats"]
        if (hashlib.sha256(data).hexdigest() != digest or report["count"] != count or
                report["identical_replays"] != 2 or report["rejected_invalid"] != 12 or
                stats["faces"] != faces or stats["edges"] != edges or
                stats["smlib_raw_equal"] != count or stats["smlib_support_bits_equal"] != count or
                stats["rust_cycles_equal"] != count or report["errors"]["smlib_support"] != 0):
            raise ValueError("changed planar sheet evidence")
    result["PlanarFaces"] = ("reviewed-branch", "bit-equal-samples", "planar.json")
    for filename, digest, count, replays in (
        ("balls.json", "f055075fe2f8ab1ef47325ff3186c2686407ebbd6bdfccae37541532ef51a2bb", 4096, 2),
        ("balls-stress.json", "e51ffcc3ab66952886185d45af6d7b2b04b2dfad40e02cd129a5f868721c048e", 10000, 1),
    ):
        data = (RESULTS / filename).read_bytes()
        report = json.loads(data)
        fields = {"topology", "poles", "knots", "surface", "edge", "tolerance"}
        if (hashlib.sha256(data).hexdigest() != digest or report["count"] != count or
                report["mesh_cases"] != count or report["positions"] != 81 * count or
                report["seam_checks"] != 18 * count or report["identical_replays"] != replays or
                report["bit_equal"]["smlib"] != dict.fromkeys(fields, count) or
                report["bit_equal"]["rust"] != dict(dict.fromkeys(fields, count), tolerance=0) or
                set(report["first_difference"]) != {"rust_tolerance"}):
            raise ValueError("changed ball primitive evidence")
    result["Ball"] = ("reviewed-branch", "bit-equal-samples", "balls.json")
    for filename, digest, count, controls, replays in (
        ("nets.json", "4a401092f3a241166b924008c2540373f6692fd1bef991b7a68c2b03daa7b741", 8192, 643710, 2),
        ("nets-holdout.json", "bb40fc33aea9b848701e97eca2d9b885484c6933f902a7daef1bcae6f08d8e2a", 2048, 159866, 2),
        ("nets-stress.json", "b2a4ffaadc9b2c37a3739f21051f3eeaac2b51d63532ad0a7f565e483cccf906", 100000, 7857202, 1),
    ):
        data = (RESULTS / filename).read_bytes()
        report = json.loads(data)
        fields = report["comparisons"]
        if (hashlib.sha256(data).hexdigest() != digest or report["count"] != count or
                report["independent"]["euclidean_controls"] != controls or
                report["identical_replays"] != replays or
                set(fields) != {"points", "metadata", "near", "creases", "knots", "smlib"} or
                any(s["tested"] != count or s["bit_equal"] != count or s["errors"]
                    for s in fields.values())):
            raise ValueError("changed surface control net evidence")
    result["ControlNets::Read"] = ("reviewed-branch", "bit-equal-samples", "nets.json")
    for filename, digest, count in (
        ("records.json", "d5fd66ea54fbea91efa53f3aa12b1b17e627f26d1334e4d081d98510cac85ca7", 467),
        ("records-stress.json", "80c3e5a035e4af04bef5027d7a55198c0c260b74704a3a51ae35b9b7f7d9db85", 4561),
    ):
        data = (RESULTS / filename).read_bytes()
        report = json.loads(data)
        net = report["comparisons"]["smlib_net"]
        if (hashlib.sha256(data).hexdigest() != digest or net["tested"] != count or
                net["bit_equal"] != count or report["identical_replays"] != 1 or
                report["sanitized"]["native"]["value_errors"]):
            raise ValueError("changed ellipse evidence")
    result["RecordCurve::CurvePieces"] = ("partial", "bit-equal-samples", "records-stress.json")
    result.update(check_levels())
    section = (RESULTS / "regions.json").read_bytes()
    report = json.loads(section)
    edges = report["comparisons"]["smlib_edges"]
    if (hashlib.sha256(section).hexdigest() !=
            "885dcf5e81a0a625f210760b4fb43f9fc676c067f01c6a0eb66f60c61c618c58" or
            edges["tested"] != 1728 or edges["bit_equal"] != 294 or
            edges["max_absolute"] > 1.e-10 or report["identical_replays"] != 2 or
            report["independent"]["smlib_curves"] != 5760):
        raise ValueError("changed plane section evidence")
    result["BodyQuery::PlaneSectionRegions"] = ("partial", "different", "regions.json")
    systems = json.loads((RESULTS / 'three-equations.json').read_text())
    digest = 'd6ee5fb592e1d38baf64062fd13468e992d58bde218a98458162bf35bbcc0002'
    if (systems['method'] != 'SmMatrix::SolveLinearSystem' or systems['seed'] != 219419 or
            systems['count'] != 100000 or
            systems['statuses'] != dict(regular=63334, warning=20000, rejected=16666) or
            systems['sha256'] != dict(reference=digest, serial=digest, parallel=digest)):
        raise ValueError('unexpected three-equation results')
    result['Detail::SolveThree'] = ('reviewed-branch', 'bit-equal-samples', 'three-equations.json')
    larger = json.loads((RESULTS / 'four-equations.json').read_text())
    digest = '3f98f65e6c3b9b202f40b493e611afea47308c3b7bc7bff9742fdb5aa8d46686'
    if (larger['order'] != 4 or
            any(larger[k] != systems[k] for k in ('seed', 'method', 'count', 'statuses')) or
            larger['sha256'] != dict(reference=digest, serial=digest, parallel=digest)):
        raise ValueError('unexpected four-equation results')
    result['Detail::SolveSmall'] = ('reviewed-branch', 'bit-equal-samples', 'four-equations.json')
    directed = json.loads((RESULTS / 'five-equations.json').read_text())
    digest = 'c64a7a200740d7550e707809ff54c5e151db6791c704683fd61e0f20af79d813'
    if (directed['order'] != 5 or
            any(directed[k] != systems[k] for k in ('seed', 'method', 'count', 'statuses')) or
            directed['sha256'] != dict(reference=digest, serial=digest, parallel=digest)):
        raise ValueError('unexpected five-equation results')
    result['Detail::SolveRows'] = ('reviewed-branch', 'bit-equal-samples', 'five-equations.json')
    tensor = json.loads((RESULTS / 'smlib-tensors.json').read_text())
    result.update(check_surface_pairs(tensor['reference']))
    result.update(check_fillet_rolls(tensor['reference']))
    result.update(check_roll_stations(tensor['reference']))
    result.update(check_roll_steps(tensor['reference']))
    result.update(check_mitre_boundary(tensor['reference']))
    result.update(check_rail_stock())
    check_mitre_march(tensor['reference'])
    result.update(check_mitre_march(tensor['reference'], fitted=True))
    result['Detail::RollChart::Trim'] = ('partial', 'bit-equal-samples', 'mitre-support-charts.json')
    jets = json.loads((RESULTS / 'line-jets.json').read_text())
    lines = json.loads((RESULTS / 'surface-lines.json').read_text())
    if '3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5' not in tensor['reference']:
        raise ValueError('unexpected SMLib revision')
    projections = check_projections(tensor['reference'])
    result['LocalCurvePoint'] = projections['local']
    result['ClosestPoint'] = result['ProjectCurvePoint'] = projections['global']
    lengths = []
    for suffix, seed, count, digest in (
            ('', 76121, 10000, '579d9f19dd707a20b61086ad4ed6d51e8b2b0db09b58adcb792caf4769c5f542'),
            ('-holdout', 89761, 10000, '3eac92da54d9dbf49416e42dfd153921b0855f71d269d24ddb34cdb892d96b1f'),
            ('-edges', None, 4498, '07db37dd09e0d05886612824d4ec87f84384cb4c15eae98c4ff205927bbbb05d')):
        report = json.loads((RESULTS / f'smlib-lengths{suffix}.json').read_text())
        if (report['reference'] != tensor['reference'] or report['count'] != count or
                report['seed'] != seed or report['input_sha256'] != digest or
                (report['native_sha256'] != report['reference_sha256']) != bool(report['different'])):
            raise ValueError('unexpected length test source or coverage')
        lengths.append(report)
    analytic = lengths[-1]['analytic']
    physical = json.loads((RESULTS / 'curves.json').read_text())['independent']
    if (analytic['circle_samples'] != 514 or analytic['reference_checksum'] != '0xb9c20e6870c4b4e9'
            or analytic['negative_domain_checksum'] != '0xba74b760687b3ec5'
            or analytic['unexpected_full_domain_past_end'] != physical['point_at_arc_length']['wrong_end_indices']):
        raise ValueError('inconsistent measurement evidence')
    for method, name, expected in (
            ('ArcLength', 'length', [10000, 10000, 4498]),
            ('FindParameterAtArcLength', 'parameter', [10000, 10000, 4498]),
            ('TangentAndCurvature', 'frame', [10000, 10000, 4288]),
            ('LengthAndMidpoint', 'midpoint', [10000, 10000, 3469]),
            ('PointAtArcLength', 'point', [9999, 9997, 4498])):
        passed = ([r['accepted'][name] for r in lengths] == expected and
                  not any(r['different'].get(name) for r in lengths))
        state = 'reviewed-branch' if name in ('length', 'parameter') else 'composed'
        result[method] = (state, 'bit-equal-samples' if passed else 'different',
                          'smlib-lengths.json + smlib-lengths-holdout.json + smlib-lengths-edges.json')
    curve_reports = []
    for file, seed, digest in (
            ('smlib-curves.json', 60017, 'be3fa5fccc373cec337d5cc49ebf115d98e54600dcec13e862e8a78e78d12ddf'),
            ('smlib-curves-holdout.json', 99371, '870f8d10fe64fca4d5c7ad64fbd3fbaf9538deeb3b4dbd2aa6050d82291b120d')):
        curves = json.loads((RESULTS / file).read_text())
        if (curves['reference'] != tensor['reference'] or curves['count'] != 10000 or
                curves['seed'] != seed or curves['input_sha256'] != digest or
                not curves['shape'] or curves['shape']['samples']['point'] != 100000):
            raise ValueError('unexpected curve test source or coverage')
        curve_reports.append(curves)
    curve_checks = {
        'Basis::Evaluate': ['basis'], 'Curve::Point': ['point'],
        'Curve::Jet': ['zero', 'jet1', 'jet2', 'jet3', 'jet4'],
        'Curve::Sides': ['sides'], 'UVSpline::Point': ['uv_point'],
        'UVSpline::Jet': ['uv_jet'], 'UVSpline::Derivatives': ['uv', 'polynomial'],
        'Curve::Insert': ['insert'], 'Curve::Segment': ['segment'],
        'Curve::Split': ['split_left', 'split_right'],
    }
    counts = dict(point=100000, zero=100000, insert=10000, segment=10000,
                  split_left=10000, split_right=10000)
    for method, blocks in curve_checks.items():
        passed = all(curves['samples'][name] == counts.get(name, 200000) and
                     curves['components'][name] > 0 and not curves['different'].get(name)
                     for curves in curve_reports for name in blocks)
        result[method] = ('reviewed-branch', 'bit-equal-samples' if passed else 'different',
                          'smlib-curves.json + smlib-curves-holdout.json')
    spans = check_spans(tensor['reference'])
    span_files = 'smlib-spans.json + smlib-spans-holdout.json'
    result['Basis::Span'] = ('reviewed-branch', 'bit-equal-samples' if spans['spans'] else 'different',
                             span_files)
    modes = {
        'Surface::Jet': [('_point', 'jet-point'), ('_first', 'first'), ('', 'scalar')],
        'Surface::SampleGrid': [('_point', 'grid-point'), ('_first', 'grid-first'), ('', 'grid')],
        'Surface::Point': [('_point', 'point')],
        'Surface::Partials': [('_partials', 'partials')],
        'Surface::Insert': [('_edits', 'edits')],
        'Surface::Split': [('_edits', 'edits')],
    }
    for method, required in modes.items():
        cases = (['random', 'seam'] if method in ('Surface::Insert', 'Surface::Split') else
                 ['random', 'seams', 'grid_2', 'grid_3', 'grid_5', 'grid_8', 'grid_16'])
        passed = all(tensor['cases'][case+suffix]['doubles'] > 0 and
                     tensor['cases'][case+suffix]['differences'][mode] == 0
                     for case in cases for suffix, mode in required)
        if method == 'Surface::Jet':
            passed &= jets['unequal'] == 0 and jets['probes'] >= 100000
        evidence = 'smlib-tensors.json' + (' + line-jets.json' if method == 'Surface::Jet' else '')
        checked = [mode for _, mode in required if mode in spans]
        if checked:
            passed &= all(spans[mode] for mode in checked)
            evidence += ' + ' + span_files
        result[method] = ('reviewed-branch', 'bit-equal-samples' if passed else 'different', evidence)
    cells = json.loads((RESULTS / 'smlib-cells.json').read_text())
    if cells['reference'] not in tensor['reference'] or len(cells['reference']) != 40:
        raise ValueError('unexpected cache revision')
    for method, begin, end in (('Detail::SurfaceCells', 0, 25), ('Detail::SurfaceCell::Clip', 25, 37)):
        passed = all(case['surfaces'] == count and case['leaves'] > 0 and
                     case['doubles'] == 37*case['leaves'] and case['clips'] == 6*case['leaves'] and
                     not any(begin <= int(k) < end for k in case['different_fields'])
                     for name, count in [('roof', 1), ('random', 1024)] for case in [cells['cases'][name]])
        result[method] = ('reviewed-branch', 'bit-equal-samples' if passed else 'different',
                          'smlib-cells.json')
    for method, mode in (('Detail::LineSolve::From', 'local'), ('Detail::LineSolve::Intersect', 'projected')):
        evidence = mode+'-lines.json'
        local = json.loads((RESULTS / evidence).read_text())
        passed = (local['reference'] == tensor['reference'] and local['mode'] == '--line-'+mode and
                  local['method'] == 'SmSurface::LocalCurveIntersect' and not local['different'] and
                  local['count'] == sum(local['counts'].values()) == 100000 and
                  len(local['categories']) == 10 and min(local['categories'].values()) == 10000)
        result[method] = ('reviewed-branch', 'bit-equal-samples' if passed else 'different', evidence)
    point = json.loads((RESULTS / 'point-min.json').read_text())
    passed = (point['reference'] == tensor['reference'] and point['mode'] == '--point-local' and
              point['method'] == 'SmSurface::LocalPointSolve' and not point['different'] and
              point['count'] == point['counts']['hit'] == 100000 and len(point['categories']) == 10 and
              set(point['categories'].values()) == {10000})
    result['Detail::MinimizePoint'] = ('reviewed-branch', 'bit-equal-samples' if passed else 'different',
                                       'point-min.json')
    edges = json.loads((RESULTS / 'boundary-lines.json').read_text())
    if (edges['reference'] != tensor['reference'] or edges['count'] != 40000 or
            edges['method'] != 'SmSurface::GlobalLineIntersect' or edges['seed'] != 25013):
        raise ValueError('unexpected boundary test source or sample count')
    roofs = json.loads((RESULTS / 'roof-lines.json').read_text())
    if (roofs['reference'] != tensor['reference'] or roofs['count'] != 1024 or
            roofs['method'] != 'SmSurface::GlobalLineIntersect' or lines['count'] != 100000):
        raise ValueError('unexpected line test source or sample count')
    for method, key in (('IntersectSurfaceLine', 'bit_equal_both'), ('BodyQuery::FaceLineHits', None)):
        matches = lines[key] if key else lines['native_vs_smlib']['bit_equal']
        passed = matches == lines['count'] and (key is not None or not roofs['different'])
        modes = ('--line-trial', '--line-ranges') if key else ('--line-trial',)
        expected = dict.fromkeys(('u_min', 'u_max', 'v_min', 'v_max'), 10000)
        passed = passed and all(not edges[m]['different'] and edges[m]['bit_equal'] == expected
                                for m in modes)
        evidence = 'surface-lines.json + boundary-lines.json'
        if not key:
            evidence += ' + roof-lines.json'
        result[method] = ('partial', 'bit-equal-samples' if passed else 'different', evidence)
    result.update(check_bands(tensor['reference']))
    result.update(check_interpolation(tensor['reference']))
    result.update(check_end_fit(tensor['reference']))
    result.update(check_weighted_spacing(tensor['reference']))
    result.update(check_elevation(tensor['reference']))
    result.update(check_tensor_reduction(tensor['reference']))
    result.update(check_iso(tensor['reference']))
    result.update(check_orientation(tensor['reference']))
    result.update(check_reversal(tensor['reference']))
    result.update(check_profile(tensor['reference']))
    result.update(check_planes(tensor['reference']))
    result.update(check_projection_batches(tensor['reference']))
    result.update(check_limited_lines(tensor['reference']))
    result.update(check_iso_jets(tensor['reference']))
    result.update(check_picks(tensor['reference']))
    result.update(check_planar_contacts(tensor['reference']))
    result.update(check_frames(tensor['reference']))
    result.update(check_round_picks(tensor['reference']))
    result.update(check_piece_witnesses(tensor['reference']))
    result.update(check_point_sets(tensor['reference']))
    result.update(check_edges(tensor['reference']))
    result.update(check_topology(tensor['reference']))
    result.update(check_tensor_removal(tensor['reference']))
    result['Surface::RemoveKnotsConstrained'] = check_protected_knots()
    result['Detail::RefineSkinRow'] = check_skin_refinement()
    result.update(check_extrema(tensor['reference']))
    result.update(check_knots(tensor['reference']))
    result.update(check_reduction(tensor['reference']))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('smlib', type=Path, help='USD BRep source/SMLib directory')
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    for path, symbol, _ in SOURCES.values():
        source = (args.smlib/'src'/path).read_text()
        for entry in symbol.split(' + '):
            precise = entry.startswith('N_FitCrv') or entry.startswith('N_FitCalcKnot') or entry in (
                'N_SrfReduceDegree', 'N_CrvReduceDegree', 'N_CrvRemoveKnot', 'N_CrvRemoveKnots')
            token = entry+'(' if precise else entry
            if token not in source:
                raise ValueError((path, entry))
    if 'SmBrep::CreateFaceFromSurface' not in (args.smlib/'src/SmBrep.cpp').read_text():
        raise ValueError('missing reference for natural planar boundaries')
    if 'SmEdge::GetFaces' not in (args.smlib/'src/SmEdge.cpp').read_text():
        raise ValueError('missing reference for face neighbours')
    for source, symbol in (('src/NL_Iges.cpp', 'N_Iges126Crv'),
                           ('src/NL_CrvBasic.cpp', 'N_CrvPruneRat'),
                           ('src/NL_CrvTool.cpp', 'N_CrvsMakeCompatibleKnotTol'),
                           ('src/NL_CrvTool.cpp', 'N_CrvRefine'),
                           ('src/NL_BasisBasic.cpp', 'N_GetCompatibleKnotVectorToTol'),
                           ('src/NL_SrfFit.cpp', 'N_FitSrfInterpParams'),
                           ('src/NL_SrfAdv.cpp', 'N_CreateSkinSrfBoundaryContinuity'),
                           ('src/SmSurface.cpp', 'SmSurface::CalculateContinuities'),
                           ('src/SmGeomUtility.cpp', 'smgu_EvaluateCurveContinuity'),
                           ('src/SmStitch.cpp', 'SmStitchCallback::SelectTopologyToKeep'),
                           ('src/NL_SrfAdv.cpp', 'N_CreateTransSweepSrf'),
                           ('src/NL_SrfAdv.cpp', 'N_CreateSweepScale'),
                           ('src/NL_SrfAdv.cpp', 'N_CreateBVectors'),
                           ('src/SmNurbsCrv.cpp', 'sm_CrvRationalBasisDerivs'),
                           ('src/SmBSplineCurve.cpp', 'SmBSplineCurve::CreateByJoining'),
                           ('src/SmBrep.cpp', 'SmBrep::CreateFacesFromSurface'),
                           ('src/SmRotationalSweepGeometry.cpp', 'SmRotationalSweepGeometry::EdgeSweepHigher'),
                           ('src/SmTopologySweep.cpp', 'SmSweepStitchCallback::SelectTopologyToKeep'),
                           ('src/SmBSplineSurface.cpp', 'SmBSplineSurface::CopyAndAddAnalytics'),
                           ('src/SmPrimitiveCreation.cpp', 'sm_CreateAnalyticRotationalSweep'),
                           ('src/NL_CrvCommon.cpp', 'N_CreateQuadraticArcTol'),
                           ('src/SmCrvOnSurf.cpp', 'SmCrvOnSurf::SurfaceCurveMaxDistanceBetween'),
                           ('src/SmSurface.cpp', 'smsurf_IsPointOnNormal'),
                           ('src/SmSurfaceDropLib.cpp', 'lNumTestPoints = 3'),
                           ('src/SmFilletStandardSolver.cpp', 'SmLinearCrossSectionFSG::CreateSurface'),
                           ('src/SmFilletSolver.cpp', 'SmFilletSolver::StepSolve'),
                           ('src/SmSurfaceIntersector.cpp', 'SmSurfaceIntersector::TraceCurve'),
                           ('src/NL_SrfCommon.cpp', 'N_CreateRuledSrf'),
                           ('src/SmPrimitiveCreation.cpp', 'SmPrimitiveCreation::CreateBox'),
                           ('src/SmAxis2Placement.cpp', 'SmAxis2Placement::TransformPoint'),
                           ('src/SmFace.cpp', 'SmFace::CalculateTightBoundingBox'),
                           ('src/SmPlane.cpp', 'SmPlane::IntersectWithPlane'),
                           ('src/SmPlane.cpp', 'SmPlane::TrimPlaneLineToPlaneDomain'),
                           ('src/SmExtent2d.cpp', 'SmExtent2d::IntersectWithInfiniteLine'),
                           ('src/SmExtent3d.cpp', 'SmExtent3d::ComputeSphereBound'),
                           ('src/SmAxis2Placement.cpp', 'SmAxis2Placement::SetCanonical'),
                           ('src/SmSurface.cpp', 'SmSSNormalizeENFO::Evaluate'),
                           ('src/SmSurfaceIntersector.cpp', 'SmSurfaceIntersector::ComputePointValues'),
                           ('src/SmLocalSolveNd.cpp', 'SmLocalSolveNd::SolveIt'),
                           ('src/SmCone.cpp', 'SmCone::ConvertUVFromNURBSToSTEP'),
                           ('src/SmEllipse.cpp', 'SmPolarConversion::ConvertToPolarParameter'),
                           ('src/SmMatrix.cpp', 'SmMatrix::SolveLinearSystem'),
                           ('src/SmLine.cpp', 'SmLine::IntersectWithLine'),
                           ('src/SmPlane.cpp', 'SmPlane::RebuildSTEPFromNURBParameters'),
                           ('src/SmLine.cpp', 'SmLine::Evaluate'),
                           ('src/SmExtent2d.cpp', 'SmExtent2d::ClipLine2d'),
                           ('src/SmSurfaceIntersector.cpp', 'SmSurfaceIntersector::ComputeNextPoint'),
                           ('src/SmGeomUtility.cpp', 'smgu_VecLinCombTwoVectors'),
                           ('src/SmAxis2Placement.cpp', 'SmAxis2Placement::GetMirrorMatrix'),
                           ('src/SmBSplineSurface.cpp', 'SmBSplineSurface::CalculateBoundingBox'),
                           ('src/SmPseudoBox.cpp', 'SmPseudoBox::IsPlanar'),
                           ('src/NL_CrvFit.cpp', 'N_FitCrvApproxKnots'),
                           ('src/SmGeomUtility.cpp', 'smgu_LinePointDistance'),
                           ('src/SmCurve.cpp', 'SmCurve::IsArc'),
                           ('src/SmEdge.cpp', 'SmEdge::IsTopological'),
                           ('src/SmVertex.cpp', 'SmVertex::IsTopologicalVertex'),
                           ('src/SmBrep.cpp', 'SmBrep::DeleteTopologicalVertex'),
                           ('src/SmSurface.cpp', 'SmSurface::CoverOtherCoincidentSurface'),
                           ('src/SmBSplineCurve.cpp', 'SmBSplineCurve::JoinWith'),
                           ('src/SmLine.cpp', 'SmLine::AdjustSTEPInterval'),
                           ('src/SmEdge.cpp', 'SmEdge::IsTangentEdge'),
                           ('../SM_API/src/SmApiQueries.cpp', 'SmApiEdgeTangent'),
                           ('inc/SmVector3d.h', 'Unitize')):
        if symbol not in (args.smlib/source).read_text():
            raise ValueError((source, symbol))
    checks = measured()
    counts = Counter()
    found = set()
    with (KERNEL/'doc/functions.csv').open(newline='') as src, args.output.open('w', newline='') as dst:
        out = csv.writer(dst, lineterminator='\n')
        out.writerow(('source', 'line', 'function', 'reference', 'scope', 'algorithm', 'output', 'evidence'))
        for row in csv.DictReader(src):
            if not row['source'].startswith('solid/'):
                continue
            method = row['function'].removeprefix('XOS::TS::Solid::')
            reference, scope = '', ''
            key = method
            if method in ('HeldKernel::Untrim', 'HeldKernel::OffsetSurface') and 'SheetView' in row['signature']:
                key += '(view)'
            if method == 'HeldKernel::FilletVariableChain' and 'VariableFit' in row['signature']:
                key += '(fit)'
            if method == 'HeldKernel::SweepSheet' and 'PointPiece' in row['signature']:
                key += '(points)'
            if method == 'HeldKernel::Thicken' and 'const PlanarSheet&' in row['signature']:
                key += '(standalone)'
            if method == 'HeldKernel::Stitch' and 'const SheetParts&' in row['signature']:
                key += '(parts)'
            if method == 'ChamferRimSurface' and 'const Body&' in row['signature']:
                key += '(picked)'
            if method == 'IntersectSurfaceLine' and 'SurfaceLineQuery' in row['signature']:
                key += '(bounded)'
            if method in ('CurveParameters', 'SurfaceParameters') and 'glm::dvec4' in row['signature']:
                key += '(dvec4)'
            if method == 'Detail::TensorEvaluator::Position' and 'const Tensor&' in row['signature']:
                key += '(net)'
            if method == 'FaceProjection::Closest' and 'span<SurfacePoint>' in row['signature']:
                key += '(batch)'
            if method == 'Detail::FilletRoll::Predict' and '= delete' in row['signature']:
                key += '(deleted)'
            if key in SOURCES:
                file, symbol, scope = SOURCES[key]
                reference = file + ' ' + symbol
                found.add(key)
            algorithm, status, evidence = checks.get(key, ('pending', 'unverified', ''))
            out.writerow((row['source'], row['line'], method, reference, scope, algorithm, status, evidence))
            counts[status] += 1
    if found != set(SOURCES):
        raise ValueError(set(SOURCES) - found)
    print(sum(counts.values()), dict(counts))


if __name__ == '__main__':
    main()
