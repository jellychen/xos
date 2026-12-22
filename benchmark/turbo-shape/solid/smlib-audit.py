"""Inventory existing C++ declarations separately from the SolidCore trait mapping."""

import argparse
from collections import Counter
import csv
import hashlib
import json
from pathlib import Path


HERE = Path(__file__).resolve().parent
KERNEL = HERE.parents[2] / 'components/turbo-shape'
RESULTS = HERE / 'results/release'
SOURCES = {
    'Detail::RefitNet': ('NL_CrvFit.cpp', 'N_FitCrvApproxKnots', 'two polynomial passes after N_SrfEvalPt, supplied uniform knots, all output controls, no whole-shell or RebuildSurface claim'),
    'PlanarFaces': ('SmBrep.cpp', 'SmBrep::CreatePlanarFacesWith3DCurves', 'accepted sheets only, bilinear support coordinates and ordered oriented source IDs per face and loop, no UV or tolerance equality claim'),
    'Ball': ('SmPrimitiveCreation.cpp', 'SmPrimitiveCreation::CreateSphere', 'full positive sphere, one oriented meridian, both pole vertices, homogeneous patch and edge, zone tolerance after right-handed orthogonal placement'),
    'ControlNets::Read': ('SmBSplineSurface.cpp', 'SmBSplineSurface::GetControlPointNet', 'U/V counts, rational flag, Euclidean coordinates and stored weights on tensor patches only'),
    'RecordCurve::CurvePieces': ('SmEllipse.cpp', 'SmEllipse::CreateCanonical', 'homogeneous poles and knot vectors for accepted axis-aligned ellipse trims, with SolidCore conic guard'),
    'BodyQuery::PlaneSectionRegions': ('SmBrep.cpp', 'SmBrep::CreatePlanarSectionCurves', 'unordered UV endpoints of 5760 curves on 1728 boxes without flush faces'),
    'BodyQuery::LevelsAlong': ('SmBrep.cpp', 'SmBrep::Transform + SmBrep::CalculateTightBoundingBox', 'Z limits of 4096 rigidly transformed boxes in supplied sketch frames'),
    'BodyQuery::LevelsAlongDirection': ('SmBrep.cpp', 'SmBrep::Transform + SmBrep::CalculateTightBoundingBox', 'Z limits on the same boxes with sketch axes supplied by cad-geom to the reference only'),
    'BodyQuery::ReachPast': ('SmBrep.cpp', 'SmBrep::Transform + SmBrep::CalculateTightBoundingBox', 'nonnegative upper Z extent of 4096 boxes using MakeUnitOrthoVectors'),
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


def measured():
    result = {'DivideBody': check_division()}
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
    tensor = json.loads((RESULTS / 'smlib-tensors.json').read_text())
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
    if 'SmEdge::GetFaces' not in (args.smlib/'src/SmEdge.cpp').read_text():
        raise ValueError('missing reference for face neighbours')
    for source, symbol in (('src/SmPrimitiveCreation.cpp', 'SmPrimitiveCreation::CreateBox'),
                           ('src/SmAxis2Placement.cpp', 'SmAxis2Placement::TransformPoint'),
                           ('src/SmFace.cpp', 'SmFace::CalculateTightBoundingBox'),
                           ('src/SmPlane.cpp', 'SmPlane::IntersectWithPlane'),
                           ('src/SmPlane.cpp', 'SmPlane::TrimPlaneLineToPlaneDomain'),
                           ('src/SmExtent2d.cpp', 'SmExtent2d::IntersectWithInfiniteLine'),
                           ('src/SmExtent3d.cpp', 'SmExtent3d::ComputeSphereBound'),
                           ('src/SmAxis2Placement.cpp', 'SmAxis2Placement::SetCanonical'),
                           ('src/SmMatrix.cpp', 'SmMatrix::SolveLinearSystem'),
                           ('src/SmLine.cpp', 'SmLine::IntersectWithLine'),
                           ('src/SmPlane.cpp', 'SmPlane::RebuildSTEPFromNURBParameters'),
                           ('src/SmLine.cpp', 'SmLine::Evaluate'),
                           ('src/SmAxis2Placement.cpp', 'SmAxis2Placement::GetMirrorMatrix'),
                           ('src/SmBSplineSurface.cpp', 'SmBSplineSurface::CalculateBoundingBox'),
                           ('src/SmPseudoBox.cpp', 'SmPseudoBox::IsPlanar'),
                           ('src/NL_CrvFit.cpp', 'N_FitCrvApproxKnots'),
                           ('src/SmCurve.cpp', 'SmCurve::IsArc'),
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
            if method == 'IntersectSurfaceLine' and 'SurfaceLineQuery' in row['signature']:
                key += '(bounded)'
            if method in ('CurveParameters', 'SurfaceParameters') and 'glm::dvec4' in row['signature']:
                key += '(dvec4)'
            if method == 'Detail::TensorEvaluator::Position' and 'const Tensor&' in row['signature']:
                key += '(net)'
            if method == 'FaceProjection::Closest' and 'span<SurfacePoint>' in row['signature']:
                key += '(batch)'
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
