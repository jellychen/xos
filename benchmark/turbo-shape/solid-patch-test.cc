/**
 * @file solid-patch-test.cc
 * @brief Checks analytic tensor solids, native trim maps, packed topology and atomic edits.
 */

#include "solid/bounded-lines.h"
#include "solid/line-jets.h"

#include <solid/solid.h>
#include <solid/surface/tensor-evaluator.h>
#include <solid/query/line-solve.h>
#include <solid/query/point-solve.h>
#include <solid/nurbs/bezier-span.h>
#include <solid/topo/shell-audit.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point = glm::dvec3;

/**
 * @brief Retains every check in release builds.
 * @param pass Required invariant.
 * @param message Failure diagnostic.
 * @throws std::runtime_error When the condition fails.
 */
void Require(bool pass, const char* message) {
    if (!pass) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Builds an exact quadratic roof with height h plus 4d u(1-u)v(1-v).
 * @param corners Eight oriented corners, bottom then top.
 * @param offset Displacement of the central control point.
 * @return A tensor patch with four straight boundary curves.
 */
Surface Roof(const std::array<Point, 8>& corners, const Point& offset) {
    const auto                uv = Basis::Uniform(2);
    std::array<glm::dvec4, 9> net;
    for (unsigned j = 0; j < 3; ++j) {
        for (unsigned i = 0; i < 3; ++i) {
            Point p = corners[4] + (.5 * i) * (corners[5] - corners[4]) +
                      (.5 * j) * (corners[7] - corners[4]);
            if (i == 1 && j == 1) {
                p += offset;
            }
            net[3 * j + i] = {p, 1.};
        }
    }
    return Surface::Nurbs(*uv, *uv, net);
}

/**
 * @brief Assembles five planar faces and a tensor roof on common topological vertices.
 * @param p Box corners.
 * @param roof Upper face.
 * @param flip Whether to give the tensor face the wrong normal.
 * @return Body or a construction failure.
 */
Body Build(const std::array<Point, 8>& p, const Surface& roof, bool flip = false) {
    constexpr unsigned rings[][4] = {
        {0, 3, 2, 1},
        {0, 1, 5, 4},
        {1, 2, 6, 5},
        {2, 3, 7, 6},
        {3, 0, 4, 7}
    };
    std::vector<TrimmedFace> faces;
    for (const auto& r : rings) {
        const auto o     = p[r[0]];
        const auto plane = Surface::Plane({o, p[r[1]] - o, p[r[3]] - o});
        faces.push_back({
            plane, false, {r[0], r[1], r[2], r[3]},
              {}
        });
    }
    faces.push_back({
        roof, flip, {4, 5, 6, 7},
          {}
    });
    return Body::FromPatches(p, faces);
}

/**
 * @brief Verifies parameter scaling, local stationarity, trim semantics and reusable batches.
 * @param p Corners of the four by three box with its roof at height two.
 */
void CheckProjection(const std::array<Point, 8>& p) {
    const std::array bounds{glm::dvec2(-1., 2.), glm::dvec2(0., 1.)};
    const auto       plane = Surface::Plane({
        {4.,  1., 7.},
        {2.,  0., 0.},
        {0., -3., 0.}
    });
    const auto       flat  = FaceProjection::Create(plane, bounds).value();
    const auto       off   = flat.Closest({10., -.5, 10.}, glm::dvec2(-4., 3.));
    Require(
        off && off.uv_ == glm::dvec2(2., .5) && off.point_ == Point(8., -.5, 7.) &&
            off.distance_ == std::sqrt(13.) && off.steps_ == 2,
        "scaled and clamped plane");
    const double nan = std::numeric_limits<double>::quiet_NaN();
    Require(
        !FaceProjection::Create(
            {
    },
            bounds) &&
            !FaceProjection::Create(plane, {glm::dvec2(1.), bounds[1]}) &&
            !FaceProjection::Create(plane, {bounds[0], glm::dvec2(0., nan)}) &&
            !FaceProjection::Create(Surface::Plane({{}, {1., 0., 0.}, {1., 1., 0.}}), bounds) &&
            !flat.Closest({}, glm::dvec2(nan)),
        "invalid projection chart and seed");

    const auto      roof = Roof(p, {0., 0., 2.});
    const BodyQuery query(Build(p, roof));
    const auto      top = query.FaceSurfaceClosest(5, {2., 1.5, 3.});
    Require(
        top && top.uv_ == glm::dvec2(.5) && top.point_ == Point(2., 1.5, 2.5) &&
            top.distance_ == .5 && top.steps_ == 1 && !FaceProjection::Create(roof, bounds),
        "quadratic roof normal and natural bounds");
    const auto center = query.FaceSurfaceClosest(5, {2., 1.5, -50.});
    Require(
        center && center.uv_ == glm::dvec2(.5) &&
            center.distance_ > glm::length(p[4] - Point(2., 1.5, -50.)),
        "stationary fallback is not a global guarantee");
    Require(
        !query.PrepareProjection(6) && !query.FaceSurfacePoints(6, {}) &&
            !query.FaceSurfaceClosest(6, {}) && !query.FaceFormTurns(6) &&
            query.FaceFormTurns(5) == false && query.FaceSurfacePoints(5, {})->empty(),
        "absent face and empty batches");

    const auto      tube = Tube(4., 1., 2.);
    const BodyQuery annulus(tube);
    const auto      through = annulus.FaceSurfaceClosest(1, {0., 0., 6.});
    Require(
        through && through.point_ == Point(0., 0., 2.) && annulus.VSpans(1, 0.)->size() == 2 &&
            annulus.FaceFormTurns(1) == false,
        "support ignores the cap hole");
    const auto wall = tube.ExactFace(2).value();
    Require(
        wall.FormTurns() == false && annulus.FaceFormTurns(2) == false &&
            annulus.FaceFormTurns(4) == false &&
            FaceExact{wall.surface_, wall.form_.ReversedChecked(0)}.FormTurns() == true,
        "intrinsic chart reversal independent of the bore sense");
    const auto                basis = Basis::Uniform(1).value();
    std::array<glm::dvec4, 4> poles;
    poles.fill({0., 0., 0., 1.});
    const auto collapsed  = Surface::Nurbs(basis, basis, poles);
    const auto degenerate = FaceProjection::Create(collapsed, {bounds[1], bounds[1]}).value();
    Require(
        degenerate.Closest(Point{}).status_ == ProjectionStatus::EVALUATION,
        "no recoverable tangents");
    const std::array invalid{
        Point{},
        Point{nan, 0., 0.},
        Point{1.}
    };
    std::array<SurfacePoint, 3> failed;
    Require(
        degenerate.Closest(invalid, failed) && failed[0].status_ == ProjectionStatus::EVALUATION &&
            failed[1].status_ == ProjectionStatus::INVALID && failed[2].steps_ == 1,
        "shared first jet failure preserves invalid target status");

    /*
     * The retained chart outlives the query index and runs across multiple grains.
     */
    const auto                solver = BodyQuery(Build(p, roof)).PrepareProjection(5).value();
    std::vector<Point>        targets(4097);
    std::vector<glm::dvec2>   seeds(targets.size());
    std::vector<SurfacePoint> results(targets.size());
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const double u = double(i % 67) / 66., v = double(i % 59) / 58.;
        targets[i] = {4. * u, 3. * v, 2. + 8. * u * (1. - u) * v * (1. - v)};
        seeds[i]   = {v, u};
    }
    targets[129].x       = nan;
    seeds[3073].y        = nan;
    const auto projected = query.FaceSurfacePoints(5, targets).value();
    Require(solver.Closest(targets, results), "batch with shared start");
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto  single = solver.Closest(targets[i]);
        const auto& hit    = results[i];
        Require(
            bool(hit) == (i != 129) && bool(hit) == bool(projected[i]) &&
                hit.status_ == single.status_ && hit.steps_ == single.steps_ &&
                hit.uv_ == single.uv_ && hit.point_ == single.point_ &&
                (!hit ||
                 (projected[i] == hit.point_ && glm::length(hit.point_ - targets[i]) < 1.e-12)),
            "ordered results and analytic on-surface residual");
    }
    Require(solver.Closest(targets, results, seeds), "batch with individual starts");
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto  single = solver.Closest(targets[i], seeds[i]);
        const auto& hit    = results[i];
        Require(
            hit.status_ == single.status_ && hit.steps_ == single.steps_ && hit.uv_ == single.uv_ &&
                hit.point_ == single.point_ && hit.distance_ == single.distance_,
            "seeded batch parity");
    }
    results[0].distance_ = 42.;
    Require(
        !solver.Closest(targets, results, std::span(seeds).first(1)) &&
            !solver.Closest(targets, std::span(results).first(1)) && results[0].distance_ == 42. &&
            !solver.Points(targets, {}),
        "wrong batch sizes leave output untouched");
}

/**
 * @brief Separates analytic matching, geometric flatness and eligibility for sketching.
 */
void CheckFaceSupport() {
    const std::array<Point, 8> p{
        Point{0, 0, 0},
        Point{4, 0, 0},
        Point{4, 3, 0},
        Point{0, 3, 0},
        Point{0, 0, 2},
        Point{4, 0, 2},
        Point{4, 3, 2},
        Point{0, 3, 2}
    };
    CheckProjection(p);
    const auto flat  = Roof(p, {});
    const auto broad = RecognizePlane(flat).value();
    const auto box   = SurfacePlanarity(flat).value();
    Require(
        broad.frame_.origin_ == p[4] && broad.scale_ == glm::dvec2(4., 3.) && box.planar_ &&
            box.regular_ && box.deviation_ == 0. && box.normal_ == Point(0., 0., 1.) &&
            box.point_ == Point(2., 1.5, 2.),
        "tensor plane scales and center");

    /*
     * Changing native speeds leaves the control hull planar. A small central
     * displacement, by contrast, passes sampling but is unsafe as a sketch plane.
     */
    const auto nonlinear = Roof(p, {.25, 0., 0.});
    const auto tiny      = Roof(p, {0., 0., 1.e-8});
    Require(
        !RecognizePlane(nonlinear) && SurfacePlanarity(nonlinear)->regular_ &&
            PlanarTensor(nonlinear) && RecognizePlane(tiny) && !SurfacePlanarity(tiny)->planar_ &&
            !PlanarTensor(tiny),
        "plane decision boundaries");
    const auto                      edge = Basis::Uniform(1).value();
    const std::array<glm::dvec4, 4> collapsed{
        {{0., 0., 0., 1.}, {1., 0., 0., 1.}, {0., 0., 0., 1.}, {1., 0., 0., 1.}}
    };
    const auto line = Surface::Nurbs(edge, edge, collapsed);
    const auto thin = SurfacePlanarity(line).value();
    Require(
        thin.planar_ && !thin.regular_ && !PlanarTensor(line) && !RecognizePlane(line),
        "collapsed net cannot place a sketch");
    auto damaged    = collapsed;
    damaged[0].w    = 0.;
    const auto pole = Surface::Nurbs(edge, edge, damaged);
    Require(
        !SurfacePlanarity(pole) && !PlanarTensor(pole) && !SurfacePlanarity({}) &&
            !SurfacePlanarity(flat, -1.) && !RecognizePlane(flat, -1.) &&
            !RecognizePlane(flat, std::numeric_limits<double>::infinity()),
        "invalid plane inputs");
    const auto profile = Curve::Line({1., 0., 0.}, {2., 0., 0.}).value();
    const auto disc    = Surface::Revolve(Revolution{profile});
    Require(
        PlanarTensor(disc.ToNurbs()).has_value() && SurfacePlanarity(disc)->planar_,
        "revolved annulus");

    const auto      body = Build(p, flat);
    const BodyQuery query(body);
    const auto      frame  = query.FacePlane(5).value();
    const auto      sketch = query.SketchPlane(5).value();
    Require(
        body && body.Check() && frame.origin_ == box.point_ &&
            glm::cross(sketch.du_, sketch.dv_) == box.normal_ && query.FacePlane(0) &&
            query.SketchPlane(0) && !query.SketchPlane(6) && !body.ExactFace(6) &&
            !BodyQuery(Body{}).SketchPlane(0),
        "oriented sketch planes");
    const auto exact   = body.ExactFace(5).value();
    const auto surface = exact.Parameters();
    Require(
        !exact.form_ && surface.ControlNet() == flat.ControlNet() &&
            surface.Form() == query.FaceSurface(5).Form(),
        "retained tensor chart");
    const auto      bowed = Build(p, Roof(p, {0., 0., 2.}));
    const BodyQuery curved(bowed);
    Require(bowed && !curved.FacePlane(5) && !curved.SketchPlane(5), "reject bowed roof");

    const auto block = Box({3., 4., 12.});
    Require(
        !Body{}.PlanarEdgesTolerance() && !Body{}.EdgeTolerance(0) &&
            block.EdgeTolerance(0) == 1.e-7 && !block.EdgeTolerance(block.Counts().edges_) &&
            block.PlanarEdgesTolerance() == 13. * 1.e-7 * 10. &&
            Box({.1, .1, .1}).PlanarEdgesTolerance() == 1.e-7 * 10.,
        "endpoint diagonal and default edge tolerance");
    const auto wall   = Cylinder(2., 3.).ExactFace(2).value();
    const auto native = wall.Parameters();
    Require(
        native && native.LinearSupport() && native.LinearSupport()->radius_ == 2. &&
            bool(wall.form_) == bool(native.ControlNet()),
        "detached cylinder parameter chart");
    if (wall.form_) {
        Require(
            std::get<AxialForm>(wall.surface_).radius_ == 2. && wall.form_.Form() == native.Form(),
            "separate wall label");
    }
    for (const auto& round : {Cylinder(2., 3.), Frustum(3., 1., 7.), Tube(4., 1., 2.)}) {
        const auto&     g = *round.Shell().geometry_;
        const BodyQuery scan(round);
        for (std::size_t f = 0; f < g.surfaces_.size(); ++f) {
            Require(
                round.ExactFace(f)->Parameters().Form() == g.surfaces_[f].Form() &&
                    scan.SketchPlane(f).has_value() == (f < 2),
                "native chart and cap selection");
        }
        for (std::size_t i = 0; i < g.tolerances_.size(); ++i) {
            Require(round.EdgeTolerance(i) == g.tolerances_[i], "stored edge tolerance");
        }
    }
}

/**
 * @brief Independently verifies reciprocal edges, one fan per position and positive volume.
 * @param body Expected source of the mesh.
 * @param mesh Completed display result.
 * @param tolerance Requested chord budget.
 * @param genus Number of through holes in the connected body.
 * @return Signed volume computed directly from packed triangles.
 */
double Audit(const Body& body, const RenderMesh& mesh, double tolerance, unsigned genus = 0) {
    const auto count = mesh.positions_.size();
    Require(
        mesh && count && count == mesh.normals_.size() && count == mesh.uvs_.size() &&
            count == mesh.weld_.size() && mesh.deviation_ <= tolerance,
        "render data");
    /*
     * Planar bodies store a reusable triangulation in their snapshot. Curved
     * bodies compute the triangle labels at the requested chord tolerance.
     */
    const auto source = body.Shell().geometry_
                            ? std::span<const std::uint32_t>(mesh.triangle_faces_)
                            : body.TriangleFaces();
    Require(source.size() == mesh.triangles_.size(), "missing labels");
    std::vector<unsigned>                            labels(body.Counts().faces_);
    std::map<unsigned, std::map<unsigned, unsigned>> fans;
    double                                           volume = 0.;
    const Point                                      origin(mesh.positions_.front());
    for (unsigned i = 0; i < mesh.triangles_.size(); ++i) {
        const auto t = mesh.triangles_[i];
        Require(t.x < count && t.y < count && t.z < count, "indices");
        ++labels.at(source[i]);
        const auto a = Point(mesh.positions_[t.x]) - origin;
        const auto b = Point(mesh.positions_[t.y]) - origin;
        const auto c = Point(mesh.positions_[t.z]) - origin;
        const auto n = glm::cross(b - a, c - a);
        Require(
            glm::dot(n, Point(mesh.normals_[t.x] + mesh.normals_[t.y] + mesh.normals_[t.z])) > 0.,
            "zero area or winding");
        volume += glm::dot(n, a) / 6.;
        for (int j = 0; j < 3; ++j) {
            const auto id = t[j];
            const auto k  = mesh.weld_[id];
            const auto p = mesh.weld_[t[(j + 1) % 3]], q = mesh.weld_[t[(j + 2) % 3]];
            Require(
                k < count && mesh.weld_[k] == k && mesh.positions_[k] == mesh.positions_[id],
                "weld");
            const auto uv = mesh.uvs_[id];
            Require(
                uv.x >= 0. && uv.x <= 1. && uv.y >= 0. && uv.y <= 1. &&
                    std::abs(glm::length(mesh.normals_[id]) - 1.) < 2e-6,
                "attributes");
            Require(k != p && p != q && q != k && fans[k].emplace(p, q).second, "directed edge");
        }
    }
    for (const auto& [id, ring] : fans) {
        const auto first   = ring.begin()->first;
        auto       current = first;
        for (std::size_t i = 0; i < ring.size(); ++i) {
            Require(!i || current != first, "split fan");
            Require(fans.at(current).contains(id), "unpaired seam");
            current = ring.at(current);
        }
        Require(current == first, "open fan");
    }
    Require(
        std::ranges::find(labels, 0u) == labels.end() && volume > 0. &&
            fans.size() + 2 * genus == mesh.triangles_.size() / 2 + 2,
        "shell Euler characteristic");
    return volume;
}

/**
 * @brief Writes one length-delimited native STEP file with its independent measurements.
 * @param i Index in the deterministic series.
 * @param body Exact source body.
 * @param step Complete memory export.
 */
void Emit(unsigned i, const Body& body, std::string_view step) {
    const auto measured = body.Centroid();
    const auto tensor   = body.Inertia().value();
    const auto bounds   = body.Bounds().value();
    std::cout << i << ' ' << step.size() << ' ' << body.Area() << ' ' << body.Volume() << ' '
              << measured.x << ' ' << measured.y << ' ' << measured.z;
    for (int j = 0; j < 3; ++j) {
        for (int k = 0; k < 3; ++k) {
            std::cout << ' ' << tensor[k][j];
        }
    }
    for (unsigned face = 0; face < body.Counts().faces_; ++face) {
        std::cout << ' ' << body.FaceArea(face).value();
    }
    for (const auto& corner : {bounds.first, bounds.second}) {
        std::cout << ' ' << corner.x << ' ' << corner.y << ' ' << corner.z;
    }
    for (unsigned face = 0; face < body.Counts().faces_; ++face) {
        if (const auto wall = body.ExactCylinderFace(face)) {
            const auto p = wall->axis_point_, n = wall->axis_;
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << n.x << ' ' << n.y << ' '
                      << n.z << ' ' << wall->radius_ << ' ' << wall->range_.x << ' '
                      << wall->range_.y << ' ' << wall->internal_ << ' '
                      << body.CylinderAngleInV(face).value();
        }
    }
    std::cout << '\n' << step;
}

/**
 * @brief Creates an orthonormal frame with independent spin, tilt and translation.
 * @param i Deterministic pose.
 * @return A base suitable for either kind of round solid.
 */
PlaneForm Placement(unsigned i) {
    const double phi = .123 * i, theta = .042 * i;
    const Point  x{std::cos(phi), std::sin(phi), 0.};
    const Point  y{-x.y * std::cos(theta), x.x * std::cos(theta), std::sin(theta)};
    const Point  origin{7. * std::sin(theta), 3. * std::cos(phi), 1.7 * std::cos(theta)};
    return {origin, x, y};
}

/**
 * @brief Checks independent moments, a welded display mesh and the STEP memory round trip.
 * @param body Swept solid.
 * @param volume Exact signed volume.
 * @param genus Through holes expected in the connected shell.
 */
void CheckSweep(const Body& body, double volume, unsigned genus = 0) {
    Require(body && body.Check() && body.Shell().IsClosedManifold(), "swept shell");
    Require(std::abs(body.Volume() - volume) < 1.e-9, "swept volume");
    const auto packed = Audit(body, body.Triangulate(.02), .02, genus);
    Require(std::abs(packed - volume) < body.Area() * .02, "swept mesh volume");
    std::string step;
    Require(bool(SaveGeometry(body, GeometryFormat::STEP, step)), "write swept STEP");
    const auto loaded = LoadGeometry(step);
    Require(loaded && loaded.bodies_.size() == 1, "read swept STEP");
    const auto& copy = loaded.bodies_.front();
    Require(
        copy.Check() && std::abs(copy.Volume() - volume) < 1.e-8 &&
            std::abs(copy.Area() - body.Area()) < 1.e-8 &&
            glm::distance(copy.Centroid(), body.Centroid()) < 1.e-9,
        "swept STEP moments");
}

/**
 * @brief Checks rational knot removal and degree elevation against the input and exact line
 * samples.
 */
void CheckSplineEditing() {
    for (unsigned d = 1; d <= 16; ++d) {
        for (const bool rational : {false, true}) {
            const auto              basis = Basis::Uniform(d, d + 3).value();
            std::vector<glm::dvec4> poles;
            for (unsigned i = 0; i < basis.Count(); ++i) {
                const double w = rational ? 1. + .13 * (i % 5) : 1.;
                poles.emplace_back(std::sin(i) * w, std::cos(i) * w, double(i) * w, w);
            }
            const auto source = Curve::Create(basis, poles).value();
            const auto raised = ElevateDegree(source, std::min(d + 1, 16u));
            Require(bool(raised), "could not elevate a regular spline");
            auto split = source;
            for (unsigned j = 0; j < d; ++j) {
                split = split.Insert(.43).value();
            }
            const auto edit = WithoutSmoothJoints(split, 1.e-7);
            Require(
                edit && edit->bound_ <= 1.e-7 &&
                    edit->curve_.Controls().size() < split.Controls().size(),
                "smooth joint retained");
            Require(
                edit->curve_.Controls().front() == poles.front() &&
                    edit->curve_.Controls().back() == poles.back(),
                "joint edit moved endpoint");
            for (unsigned j = 0; j <= 256; ++j) {
                const auto t = double(j) / 256.;
                Require(
                    glm::distance(edit->curve_.Point(t).value(), split.Point(t).value()) <=
                        edit->bound_ + 1.e-12,
                    "optimistic removal bound");
                Require(
                    glm::distance(raised->Point(t).value(), source.Point(t).value()) < 1.e-9,
                    "degree elevation moved spline");
            }
            Require(bool(CurveDistance(source, split)) != rational, "invalid distance support");
        }
    }

    for (unsigned i = 0; i < 100000; ++i) {
        const auto   t = (i + 1.) / 100001.;
        const double w = i % 2 ? 1. + t : 1.;
        const Point  a(t, -1., .5), b(2., t, -2.);
        const auto   source =
            Curve::Create(
                Basis::Uniform(1).value(), std::array{glm::dvec4(a, 1.), glm::dvec4(b * w, w)})
                .value();
        const auto split = source.Insert(t).value();
        const auto edit  = WithoutSmoothJoints(split, 1.e-10);
        Require(
            edit && edit->curve_.Space() == source.Space() && edit->bound_ <= 1.e-10,
            "redundant rational line joint");
        const auto exact = ((1. - t) * a + (t * w) * b) / (1. - t + t * w);
        Require(
            glm::distance(edit->curve_.Point(t).value(), exact) < 1.e-13,
            "rational line after joint removal");
    }
}

/**
 * @brief Keeps endpoint evaluation independent of cached support and structural trimming.
 */
void CheckEndSpans() {
    using Pole             = glm::dvec4;
    constexpr double d     = 0x1p-44;
    const auto       knots = Basis::Adopt(1, {0., 0., d, .5, 1. - d, 1., 1.}).value();
    Require(
        knots.Span(-1.) == 2 && knots.Span(0.) == 2 && knots.Span(d * .5) == 1 &&
            knots.Span(.5, true) == 2 && knots.Span(.5) == 3 && knots.Span(1.) == 3 &&
            knots.Span(2.) == 3,
        "end span tolerance or side selection");
    const auto       u = Basis::Adopt(1, {0., 0., d, 1., 1.}).value();
    const auto       v = Basis::Uniform(1).value();
    const std::array net{
        Pole(0., 0., 0., 1.),
        Pole(2., 0., 0., 1.),
        Pole(5., 0., 0., 1.),
        Pole(0., 1., 0., 1.),
        Pole(2., 1., 0., 1.),
        Pole(5., 1., 0., 1.)};
    const auto              sheet = Surface::Nurbs(u, v, net);
    Detail::TensorEvaluator patch(*sheet.ControlNet());
    const auto              inside = patch.Evaluate(d * .5, 0., true);
    const auto              cached = patch.Evaluate(0., 0., true);
    const auto              fresh  = sheet.Jet(0., 0.);
    const auto              point  = sheet.Point(0., 0.);
    Require(
        inside && inside->point_.x == 1. && cached && fresh && cached->du_ == fresh->du_ &&
            cached->point_ == fresh->point_ && fresh->du_.x > 2.9 && fresh->du_.x < 3.1 && point &&
            point->x == 0.,
        "cached endpoint reused a tiny interval");
    const auto mesh = sheet.Triangulate();
    Require(
        mesh.status_ == MeshStatus::PRECISION && mesh.positions_.empty(),
        "published a mesh with inconsistent endpoint supports");
    const auto curve   = Curve::Create(u, std::span(net).first(3)).value();
    const auto clipped = curve.Segment(0., d);
    Require(
        clipped && clipped->Controls().front() == net[0] && clipped->Controls().back() == net[1],
        "structural trim lost the first nonempty interval");
}

/**
 * @brief Checks alternating degree changes, native thresholds and unsafe tensor candidates.
 */
void CheckTensorReduction() {
    using Pole             = glm::dvec4;
    const auto   linear    = Basis::Uniform(1).value();
    const auto   quadratic = Basis::Uniform(2).value();
    const double below     = std::nextafter(1., 0.);
    for (double w : {1., 2.}) {
        const std::array net{
            Pole(0., 0., 0., 1.), Pole(1., 0., 0., 1.), Pole(0., 1., 0., 1.), Pole(w, w, w, w)};
        const auto base    = Surface::Nurbs(linear, linear, net);
        const auto raised  = base.ElevateDegree(0, 2).ElevateDegree(1, 2);
        const auto raw     = raised.ReduceDegree(0.);
        const auto checked = raised.ReduceDegreeChecked(1.e-9);
        Require(
            raw && checked && raw.ControlNet()->basis_ == base.ControlNet()->basis_ &&
                raw.ControlNet()->controls_ == base.ControlNet()->controls_ &&
                checked.ControlNet()->basis_ == raw.ControlNet()->basis_ &&
                checked.ControlNet()->controls_ == raw.ControlNet()->controls_ &&
                !raised.IsKnotRemovalWithin(raw, 100.),
            "tensor reduction round trip");
        const auto retained = base.ReduceDegree(1.);
        double     error    = -1.;
        Require(
            !base.ReduceDegreeOnce(0, 0., &error) && error == 0. &&
                retained.ControlNet() == base.ControlNet() && !raised.ReduceDegreeOnce(2, 1.) &&
                !raised.ReduceDegree(-1.) &&
                !raised.ReduceDegreeChecked(std::numeric_limits<double>::quiet_NaN()) &&
                !Surface{}.ReduceDegree(1.),
            "invalid tensor reduction");
    }

    for (unsigned axis = 0; axis < 2; ++axis) {
        std::array<Pole, 6> net;
        for (unsigned j = 0; j < 2; ++j) {
            for (unsigned i = 0; i < 3; ++i) {
                net[axis ? i * 2 + j : j * 3 + i] = Pole(i, j, i == 1 ? 2. : 0., 1.);
            }
        }
        const auto original =
            axis ? Surface::Nurbs(linear, quadratic, net) : Surface::Nurbs(quadratic, linear, net);
        const auto retained = original.ReduceDegree(below);
        double     error    = -1.;
        Require(
            !original.ReduceDegreeOnce(axis, below, &error) && error == 1. &&
                retained.ControlNet() == original.ControlNet(),
            "tensor reduction below threshold");
        const auto at   = original.ReduceDegreeOnce(axis, 1., &error);
        const auto safe = original.ReduceDegreeOnceChecked(axis, 2.1);
        Require(
            at && error == 1. && at.ControlNet()->basis_[axis] == linear &&
                !original.ReduceDegreeOnceChecked(axis, 1.) && safe &&
                safe.ControlNet()->controls_ == at.ControlNet()->controls_ &&
                std::ranges::equal(net, original.ControlNet()->controls_),
            "tensor reduction threshold or changed input");
    }

    std::array<Pole, 8> weighted;
    for (unsigned i = 0; i < weighted.size(); ++i) {
        const auto k = i % 4;
        weighted[i]  = Pole(k, i / 4, 0., 1.) * (k == 1 || k == 2 ? .125 : 1.);
    }
    const auto cubic  = Surface::Nurbs(Basis::Uniform(3).value(), linear, weighted);
    const auto unsafe = cubic.ReduceDegreeOnce(0, 1000.);
    Require(
        unsafe && unsafe.ControlNet()->controls_[1].w == -.3125 &&
            !cubic.ReduceDegreeOnceChecked(0, 1000.) &&
            std::ranges::equal(weighted, cubic.ControlNet()->controls_),
        "negative projective tensor weight");

    const auto              u = Basis::Uniform(4, 23).value(), v = Basis::Uniform(3, 67).value();
    const std::vector<Pole> flat(u.Count() * v.Count(), Pole(0., 0., 0., 1.));
    const auto              many    = Surface::Nurbs(u, v, flat);
    const auto              reduced = many.ReduceDegree(0.);
    Require(
        many.ReduceDegreeOnce(0, 0.) && many.ReduceDegreeOnce(1, 0.) && reduced &&
            reduced.ControlNet()->controls_.size() == 4 &&
            std::ranges::equal(flat, many.ControlNet()->controls_),
        "multi-span tensor reduction scratch windows");
}

/**
 * @brief Exercises both tensor directions, exact reconstruction and partial native writes.
 */
void CheckTensorKnotRemoval() {
    using Pole       = glm::dvec4;
    const auto space = Basis::Uniform(2).value();
    for (bool rational : {false, true}) {
        std::array<Pole, 9> poles;
        for (unsigned j = 0; j < 3; ++j) {
            for (unsigned i = 0; i < 3; ++i) {
                const double w   = rational && i == 1 && j == 1 ? .5 : 1.;
                poles[j * 3 + i] = Pole(i, j, i * j, 1.) * w;
            }
        }
        const auto base = Surface::Nurbs(space, space, poles);
        const auto full = base.Insert(0, .5).Insert(1, .5).Insert(0, .5).Insert(1, .5);
        Require(full && !base.IsKnotRemovalWithin(full, 100.), "tensor knot subset");
        for (unsigned axis = 0; axis < 2; ++axis) {
            unsigned   removed  = 99;
            const auto residual = full.KnotRemovalError(axis, .5);
            const auto reduced  = full.RemoveKnot(axis, .5, 4, 1.e-8, &removed);
            Require(
                residual && *residual == 0. && removed == 2 && reduced &&
                    reduced.ControlNet()->basis_[axis] == space &&
                    full.IsKnotRemovalWithin(reduced, 1.e-8),
                "tensor duplicate removal");
            const auto one = full.RemoveKnots(1.e-8, axis);
            Require(
                one && one.ControlNet()->controls_ == reduced.ControlNet()->controls_ &&
                    full.IsKnotRemovalWithin(one, 1.e-8),
                "one-axis tensor sweep");
            const auto absent = full.RemoveKnot(axis, .25, 1, 1., &removed);
            Require(
                absent && !removed && absent.ControlNet() == full.ControlNet() &&
                    !full.KnotRemovalError(axis, .25) && !full.RemoveKnot(axis, 1., 1, 1.),
                "absent tensor knot and endpoint");
        }
        const std::array keep{.5};
        const auto       locked  = full.RemoveKnotsConstrained(1.e-8, keep, keep);
        const auto       oneAxis = full.RemoveKnotsConstrained(1.e-8, keep, {});
        const auto       shifted = full.Insert(0, .25).Insert(0, .75).RemoveKnotsConstrained(
            1.e-8, full.ControlNet()->basis_[0].Knots(), keep);
        Require(
            locked && locked.ControlNet()->basis_ == full.ControlNet()->basis_ &&
                locked.ControlNet()->controls_ == full.ControlNet()->controls_ && oneAxis &&
                oneAxis.ControlNet()->basis_[0] == full.ControlNet()->basis_[0] &&
                oneAxis.ControlNet()->basis_[1] == space && shifted &&
                shifted.ControlNet()->basis_ == full.ControlNet()->basis_ &&
                full.IsKnotRemovalWithin(oneAxis, 1.e-8),
            "protected knots must survive rank refresh with full multiplicity");
        Require(
            !full.RemoveKnotsConstrained(1., std::array{.5, 0.}, {}) &&
                !full.RemoveKnotsConstrained(1., {}, std::array{.25}) &&
                !full.RemoveKnotsConstrained(
                    1., {}, std::array{std::numeric_limits<double>::quiet_NaN()}) &&
                !full.RemoveKnotsConstrained(1., keep, keep, 3),
            "invalid tensor constraints");
        const auto clean = full.RemoveKnots(1.e-8);
        Require(
            clean && clean.ControlNet()->basis_ == base.ControlNet()->basis_ &&
                clean.ControlNet()->controls_ == base.ControlNet()->controls_ &&
                full.IsKnotRemovalWithin(clean, 1.e-8) && full.ControlNet()->controls_.size() == 25,
            "simultaneous removal changed the input or the base net");
        auto altered = *base.ControlNet();
        altered.controls_[4].z += 1.;
        const auto displaced = Surface::Nurbs(std::move(altered));
        Require(
            !full.IsKnotRemovalWithin(displaced, .01) && !full.RemoveKnots(-1.) &&
                !full.RemoveKnots(1., 3) && !full.RemoveKnot(2, .5, 1, 1.) &&
                !full.KnotRemovalError(2, .5) &&
                !full.RemoveKnots(std::numeric_limits<double>::infinity()),
            "invalid tensor removal or unverified displacement");
    }

    /*
     * The second line rejects the pass after the first was already rewritten.
     * Preserve the raw reference record without allowing a model edit.
     */
    const auto line   = Basis::Uniform(1).value();
    const auto curved = Basis::Adopt(2, {0., 0., 0., .5, 1., 1., 1.}).value();
    for (unsigned axis = 0; axis < 2; ++axis) {
        std::array<Pole, 8> net;
        const std::array    x{0., .5, 1.5, 2.};
        for (unsigned j = 0; j < 2; ++j) {
            for (unsigned i = 0; i < 4; ++i) {
                net[axis ? i * 2 + j : j * 4 + i] =
                    Pole(x[i], j, i == 1 ? (j ? 4. : .125) : 0., 1.);
            }
        }
        const auto original =
            axis ? Surface::Nurbs(line, curved, net) : Surface::Nurbs(curved, line, net);
        unsigned   removed = 1;
        const auto result  = original.RemoveKnot(axis, .5, 1, .3, &removed);
        Require(
            result && !removed && original.KnotRemovalError(axis, .5) == 8. &&
                original.ControlNet()->controls_ != result.ControlNet()->controls_ &&
                !original.IsKnotRemovalWithin(result, 100.) &&
                std::ranges::equal(net, original.ControlNet()->controls_),
            "conditional tensor refusal published a partial write");
    }
}

/**
 * @brief Verifies native knot budgets, independent displacement checks and protected jets.
 */
void CheckKnotRemoval() {
    using Pole = glm::dvec4;
    using Kind = KnotConstraint::Kind;

    /*
     * A triangular hat has a unit removal residual and a known peak at one half.
     */
    const auto       space = Basis::Adopt(1, {0., 0., .5, 1., 1.}).value();
    const std::array poles{Pole(0., 0., 0., 1.), Pole(.5, 1., 0., 1.), Pole(1., 0., 0., 1.)};
    const auto       source  = Curve::Create(space, poles).value();
    const auto       below   = std::nextafter(1., 0.);
    unsigned         removed = 99;
    Require(
        KnotRemovalError(source, .5) == 1. && !KnotRemovalError(source, .4) &&
            !KnotRemovalError(source, 0.),
        "knot residual");
    const auto kept = RemoveKnot(source, .5, 2, below, &removed);
    Require(kept && !removed && kept->Space() == space, "knot below threshold");
    const auto line = RemoveKnot(source, .5, 2, 1., &removed);
    Require(
        line && removed == 1 && line->Controls().size() == 2 &&
            !IsKnotRemovalWithin(source, *line, below) && IsKnotRemovalWithin(source, *line, 2.),
        "knot threshold");
    const auto absent = RemoveKnot(source, .25, 1, 1., &removed);
    Require(
        absent && absent->Space() == space && removed == 0 &&
            !RemoveKnot(source, 1., 1, 1., &removed) && !removed && !RemoveKnots(source, -1.) &&
            !RemoveSmoothJoints(source, std::numeric_limits<double>::infinity()),
        "invalid removal input");

    const std::array locked{
        KnotConstraint{.5, Kind::POINT}
    };
    const std::array endpoint{
        KnotConstraint{0., Kind::DERIVATIVE}
    };
    const std::array invalid{
        KnotConstraint{.3, static_cast<Kind>(0)}
    };
    const auto fixed = RemoveKnotsConstrained(source, locked, 2.);
    const auto free  = RemoveKnotsConstrained(source, endpoint, 2.);
    Require(
        fixed && fixed->Space() == space && IsKnotRemovalWithin(source, *fixed, 0., locked) &&
            free && free->Space() == line->Space() &&
            !IsKnotRemovalWithin(source, *free, 2., endpoint) &&
            !IsKnotRemovalWithin(source, *free, 2., locked) &&
            !RemoveKnotsConstrained(source, invalid, 2.) &&
            !IsKnotRemovalWithin(source, source, 0., invalid),
        "knot support window or endpoint derivative");

    /*
     * Multiple-copy compaction must keep the original inputs and both endpoint poles.
     */
    for (unsigned p = 1; p <= 16; ++p) {
        for (bool rational : {false, true}) {
            const auto        basis = Basis::Uniform(p).value();
            std::vector<Pole> net;
            for (unsigned j = 0; j <= p; ++j) {
                const double w = rational ? 1. + double(j) / 32. : 1.;
                net.emplace_back(w * j, w * (j % 3), 0., w);
            }
            const auto base  = Curve::Create(basis, net).value();
            auto       split = base;
            for (unsigned j = 0; j < p; ++j) {
                split = split.Insert(.5).value();
            }
            const auto original = split;
            const auto compact  = RemoveKnot(split, .5, 2 * p, 1.e-7, &removed);
            Require(
                compact && removed == p && compact->Space() == basis &&
                    compact->Controls().front() == net.front() &&
                    compact->Controls().back() == net.back() &&
                    IsKnotRemovalWithin(split, *compact, 1.e-7),
                "multi-copy inverse insertion");
            const auto all    = RemoveKnots(split, 1.e-7);
            const auto joints = RemoveSmoothJoints(split, 1.e-7);
            Require(
                all && joints && all->Space() == basis && joints->Space() == basis &&
                    IsKnotRemovalWithin(split, *all, 1.e-7) &&
                    IsKnotRemovalWithin(split, *joints, 1.e-7) &&
                    split.Space() == original.Space() &&
                    std::ranges::equal(split.Controls(), original.Controls()),
                "global removal or original mutation");
        }
    }
}

/**
 * @brief Exercises the indexed trim path on many holes and both plane orientations.
 */
void CheckIndexedTrims() {
    constexpr double kTol = 1.e-8;
    Region           grid;
    grid.frame_ = {
        {123., -456., 789.},
        {  .6,    .8,   0.},
        {  0.,    0.,   1.}
    };
    grid.outer_ = {
        { 0.,  0.},
        {25.,  0.},
        {25., 25.},
        { 0., 25.}
    };
    for (unsigned row = 0; row < 8; ++row) {
        for (unsigned col = 0; col < 8; ++col) {
            const double a = 1. + 3. * col, b = 1. + 3. * row;
            grid.holes_.push_back({
                {     a,      b},
                {a + 1.,      b},
                {a + 1., b + 1.},
                {     a, b + 1.}
            });
        }
    }
    const auto body = Extrude(grid, 3.);
    Require(body && body.Shell().IsClosedManifold(), "64 through holes");
    const BodyQuery q(body);
    const auto&     frame = grid.frame_;
    const auto      axis  = glm::cross(frame.du_, frame.dv_);
    for (unsigned i = 0; i < 10000; ++i) {
        const double a    = 25. * ((i * 271u) % 10007u + .25) / 10007.,
                     b    = 25. * ((i * 3347u) % 10009u + .75) / 10009.;
        const auto inHole = [](double x) {
            return x < 24. && std::fmod(x, 3.) > 1. && std::fmod(x, 3.) < 2.;
        };
        const bool inside = !(inHole(a) && inHole(b));
        const auto base   = frame.origin_ + a * frame.du_ + b * frame.dv_;
        const auto ray    = q.Ray(base - axis, axis, kTol);
        Require(
            q.Contains(0, base, kTol) == inside &&
                q.Contains(1, base + 3. * axis, kTol) == inside && ray &&
                ray->size() == (inside ? 2u : 0u),
            "indexed crossing");
    }
    for (const auto& hole : grid.holes_) {
        const auto                   v = hole.front();
        const auto                   p = frame.origin_ + v.x * frame.du_ + (v.y + .5) * frame.dv_;
        const std::array<PickRay, 2> picks{
            PickRay{                 p - axis, axis},
            PickRay{p - .5 * frame.dv_ - axis, axis}
        };
        const auto selected = q.FireRays(picks);
        Require(
            selected[0].edge_ && !selected[0].vertex_ && selected[1].vertex_ && !selected[1].edge_,
            "indexed hole picks");
        Require(
            q.Contains(0, p, kTol) == true &&
                q.Contains(0, p + .9 * kTol * frame.du_, kTol) == true &&
                q.Contains(0, p + 1.1 * kTol * frame.du_, kTol) == false,
            "indexed hole distance");
    }
}

/**
 * @brief Exercises complete, failed and ambiguous measurements on the same retained topology.
 */
void CheckSelection() {
    const BodyQuery              q(Box({8., 6., 4.}));
    const Point                  x{1., 0., 0.}, y{0., 1., 0.}, z{0., 0., 1.};
    const Point                  p{2., 3., 0.};
    const std::array<PickRay, 5> rays{
        PickRay{        p - z,  z},
        PickRay{        p - z, {}},
        PickRay{        p - z, -z},
        PickRay{{2., 0., -1.},  z},
        PickRay{           -z,  z}
    };
    const auto picks = q.FireRays(rays);
    Require(
        picks.size() == rays.size() && picks[0].status_ == PickStatus::HIT && !picks[0].edge_ &&
            !picks[0].vertex_ && picks[0].normal_ == -z &&
            picks[1].status_ == PickStatus::INVALID && picks[2].status_ == PickStatus::MISS &&
            picks[3].status_ == PickStatus::HIT && picks[3].edge_ && !picks[3].vertex_ &&
            picks[4].status_ == PickStatus::HIT && picks[4].vertex_ && !picks[4].edge_,
        "ordered vertex and edge picks");
    const auto face   = picks[0].hit_.face_;
    const auto edge   = *picks[3].edge_;
    const auto vertex = *picks[4].vertex_;
    const auto plane  = q.FacePlane(face);
    Require(
        plane && glm::cross(plane->du_, plane->dv_) == -z && q.VertexPoint(vertex) == Point{} &&
            q.EdgeIsLine(edge) && q.FaceSense(face) == true && !q.FacePlane(999) &&
            !q.FaceSense(999) && !q.VertexPoint(999) && !q.EdgeIsLine(999),
        "selection topology");
    const auto level = q.FaceSquareLevel(face, -2. * z, p + z);
    Require(
        level && level->x == 1. && level->y == q.ZoneTolerance() &&
            !q.FaceSquareLevel(face, x, {}) && !q.FaceSquareLevel(face, {}, {}),
        "signed face level");
    const std::array<std::size_t, 1> edges{edge}, faces{face};
    const auto                       onEdge = q.ClosestToPoint(p, {}, edges);
    Require(
        onEdge && onEdge->first == 2. * x && onEdge->second == 3. &&
            !q.ClosestToPoint(p, faces, edges) && !q.ClosestToPoint(p, {}) &&
            !q.PointOnFace(face, p, -1.) && q.PointOnFace(face, p + 1.e-6 * z, 1.e-5) == p &&
            !q.FaceLineHit(face, p, x) && !q.FaceLineHit(face, p, z, -1.) &&
            q.FaceLineHit(face, p + z, z) == p,
        "bounded selection and backward line");
    const auto tangent  = q.MaterialSidesAt(p, x);
    const auto backward = q.FaceLineHits(face, p + z, z);
    Require(
        backward && backward->size() == 1 && backward->front().parameter_ == -1. &&
            backward->front().point_ == p && !q.FaceLineHits(face, p, x),
        "signed planar line");
    const auto ridge = q.MaterialSidesAt(2. * x, y - z);
    Require(
        tangent && tangent->negative_ && tangent->positive_ && ridge && !ridge->negative_ &&
            !ridge->positive_ && !q.MaterialSidesAt(p, {}),
        "tangent and ambiguous boundary");
    const std::array<Point, 3> bad{
        p, p + z, Point{NAN, 0., 0.}
    };
    Require(
        !q.PointClasses(bad) && !q.FaceDistances(face, bad) && !q.Classify(bad.back()),
        "unresolved batch must be atomic");

    const BodyQuery round(Tube(6., 4., 8.));
    const auto      cap = round.PointOnFace(0, {}, 1.e-5, true);
    Require(
        cap && *cap == Point{} && !round.PointOnFace(0, {}, 1.e-5) && !round.FacePlane(2) &&
            !round.FaceSquareLevel(2, z, {}),
        "outline includes bore but trimmed face does not");
    for (std::size_t f = 2; f < 6; ++f) {
        const auto   pos  = round.FaceLineHit(f, 4. * z, x);
        const auto   neg  = round.FaceLineHit(f, 4. * z, -x);
        const double r    = f < 4 ? 6. : 4.;
        const auto   both = round.FaceLineHits(f, 4. * z, x);
        Require(
            both && both->size() == 2 && both->front().parameter_ == -r &&
                both->back().parameter_ == r,
            "signed axial line");
        Require(
            pos && neg && *pos == 4. * z + r * x && *neg == 4. * z - r * x,
            "tied line hits prefer the forward half");
        const auto uv = round.FaceUV(f, *pos, 1.e-6);
        const auto n  = round.FaceSurface(f).Jet(uv->x, uv->y, 1)->Normal();
        Require(
            n && round.FaceSense(f) == (glm::dot(*n, x) * (f < 4 ? 1. : -1.) > 0.),
            "orientation of split outer and bore faces");
    }
}

/**
 * @brief Exercises wall passage, retained state, tolerances and resource bounds.
 */
void CheckWallScan() {
    using enum WallVerdict;
    using UV = glm::dvec2;
    const std::array<std::size_t, 1> bottom{0};
    const std::array<UV, 3>          points{
        UV{  2., 1.},
        UV{4.01, 2.},
        UV{ -1., 2.}
    };
    const std::array<WallLine, 3> lines{
        WallLine{ {0., 2.}, {10., 2.}},
        WallLine{{10., 2.},  {0., 2.}},
        WallLine{ {2., 1.},  {2., 1.}}
    };
    Region region;
    region.outer_ = {
        { 0., 0.},
        {10., 0.},
        {10., 4.},
        { 0., 4.}
    };
    region.holes_ = {
        {{4.005, 1.}, {4.005, 3.}, {4.025, 3.}, {4.025, 1.}}
    };
    const auto  body = Extrude(region, 5.);
    BodyHistory history;
    Require(body && history.Commit(body), "wall scan fixture");
    const BodyQuery original(history.Current());
    WallQuery       q;
    q.faces_        = bottom;
    q.points_       = points;
    q.lines_        = lines;
    q.front_        = 0.;
    const auto scan = original.ScanWall(q);
    Require(
        scan && scan->points_ == std::vector<WallVerdict>{FLAT, OPEN, OFF} &&
            scan->exits_ == std::vector<double>{5., 0., 0.} && !scan->tube_ && !scan->taper_ &&
            scan->thickness_ == 5. && scan->lines_.size() == 3 && scan->lines_.back().size() == 1 &&
            scan->lines_.back()[0].verdict_ == FLAT,
        "wall passage at zero front clearance");
    for (unsigned i = 0; i < 2; ++i) {
        const auto& runs = scan->lines_[i];
        Require(
            runs.size() == 3 && runs[0].verdict_ == FLAT && runs[1].verdict_ == OPEN &&
                runs[2].verdict_ == FLAT &&
                std::abs(10. * runs[1].from_ - (i ? 5.975 : 4.005)) <= .0101 &&
                std::abs(10. * runs[2].from_ - (i ? 5.995 : 4.025)) <= .0101,
            "sub-grid wall slot");
    }
    Require(
        history.Commit(body.WithHeight(8.)) && history.Undo() &&
            BodyQuery(history.Current()).ScanWall(q).value().thickness_ == 5. &&
            !history.Commit(Body{}) && history.Redo() &&
            BodyQuery(history.Current()).ScanWall(q).value().thickness_ == 8. &&
            original.ScanWall(q).value().exits_ == scan->exits_,
        "retained wall query");

    const BodyQuery         tube(Tube(6., 4., 8.));
    const std::array<UV, 3> axial{
        UV{ 0., 0.},
        UV{ 5., 0.},
        UV{6.5, 0.}
    };
    q.lines_       = {};
    q.points_      = axial;
    const auto cap = tube.ScanWall(q);
    Require(
        cap && cap->points_ == std::vector<WallVerdict>{OPEN, FLAT, OFF} && cap->thickness_ == 8.,
        "annular cap wall scan");
    const auto inside = tube.Ray({0., 0., 4.}, {0., 1., 0.}, 1.e-8);
    Require(inside && inside->size() == 2, "bore selection");
    const std::array<std::size_t, 1> bore{inside->front().face_};
    const std::array<UV, 2>          radii{
        UV{0., 0.},
        UV{1., 0.}
    };
    q.faces_        = bore;
    q.origin_       = {0., 4., 4.};
    q.y_            = {0., 0., -1.};
    q.front_        = 2.;
    q.points_       = radii;
    const auto root = tube.ScanWall(q);
    Require(
        root && root->points_ == std::vector<WallVerdict>{BEHIND, ROOT_RADIUS},
        "concave radius and curved back");

    /*
     * Both the regular grid and a 64-sample line miss this offset groove.
     * Its floor is the closest back plane, including at the frame origin.
     */
    Region stepped;
    stepped.outer_ = {
        {-50.,  0.},
        { 50.,  0.},
        { 50., 20.},
        {  1., 20.},
        {  1.,  5.},
        {  .8,  5.},
        {  .8, 20.},
        {-50., 20.}
    };
    const BodyQuery recess(Extrude(stepped, 25.));
    const auto      entry = recess.Ray({30., -2., 12.}, {0., 1., 0.}, 1.e-8).value().front();
    const std::array<std::size_t, 1> front{entry.face_};
    const std::array<UV, 2>          samples{
        UV{10., 0.},
        UV{ .9, 0.}
    };
    const std::array<WallLine, 1> cuts{
        WallLine{{-40., 0.}, {40., 0.}}
    };
    q.faces_        = front;
    q.origin_       = {0., 0., 12.};
    q.points_       = samples;
    q.lines_        = cuts;
    const auto step = recess.ScanWall(q);
    Require(
        step && step->thickness_ == 5. && step->points_ == std::vector<WallVerdict>{BEHIND, FLAT} &&
            step->exits_ == std::vector<double>{0., 5.} && step->lines_[0].size() == 3 &&
            step->lines_[0][1].verdict_ == FLAT,
        "narrow recessed back plane");
    q        = WallQuery{};
    q.faces_ = bottom;
    const BodyQuery thinTube(Tube(10., 9.99, 7.));
    Require(thinTube.ScanWall(q).value().thickness_ == 7., "narrow annular back plane");

    const auto refused = [&](WallQuery invalid) { return !original.ScanWall(invalid); };
    q                  = WallQuery{};
    Require(
        refused(q) && !BodyQuery(Body{}).ZoneTolerance() &&
            original.ZoneTolerance() == ZoneTolerance(),
        "empty wall query");
    const std::array<std::size_t, 1> absent{900};
    q.faces_ = absent;
    Require(refused(q), "unknown wall face");
    q.faces_ = bottom;
    q.reach_ = 2001.;
    Require(refused(q), "wall reach limit");
    q.reach_ = 5.;
    q.y_     = {1., 1.e-10, 0.};
    Require(refused(q), "wall axes nearly collinear");
    q.y_        = {0., 1., 0.};
    q.origin_.x = std::numeric_limits<double>::infinity();
    Require(refused(q), "infinite wall origin");
    q.origin_ = {};
    const std::vector<UV> many(4097, {.5, .5});
    q.points_ = many;
    Require(refused(q), "wall point limit");
    q.points_        = std::span(many).first(4096);
    const auto batch = original.ScanWall(q);
    Require(
        batch && batch->points_.size() == 4096 &&
            std::ranges::all_of(batch->exits_, [](double d) { return d == 5.; }),
        "full wall point batch");
    q.points_ = {};
    const std::vector<WallLine> segments(257, lines[0]);
    q.lines_ = segments;
    Require(refused(q), "wall segment limit");
    q.lines_ = {};
    const std::vector<std::size_t> faces(65, 0);
    q.faces_ = faces;
    Require(refused(q), "wall face limit");
}

/**
 * @brief Verifies shell queries on holes, seams, ambiguous hits and retained history.
 */
void CheckBodyQuery() {
    constexpr double kTol = 1.e-8;
    const Point      x{1., 0., 0.}, y{0., 1., 0.}, z{0., 0., 1.};
    const BodyQuery  empty(Body{});
    Require(
        !empty && !empty.Snapshot() && !empty.Ray({}, x, kTol) && !empty.Contains(0, {}, kTol) &&
            !empty.FaceNormal(0, {}),
        "empty body query");
    Region frame;
    frame.outer_ = {
        {0., 0.},
        {9., 0.},
        {9., 8.},
        {0., 8.}
    };
    frame.holes_ = {
        {{1., 1.}, {3., 1.}, {3., 7.}, {1., 7.}},
        {{5., 1.}, {8., 1.}, {8., 7.}, {5., 7.}}
    };
    const auto  base = Extrude(frame, 5.);
    BodyHistory timeline;
    Require(base && timeline.Commit(base), "query fixture");
    const BodyQuery query(timeline.Current());
    Require(
        timeline.Commit(base.WithHeight(7.)) && timeline.Undo() && !timeline.Commit(Body{}) &&
            timeline.Redo(),
        "query history");
    Require(
        &query.Snapshot().Shell() == &base.Shell() &&
            query.MaterialAt({.5, 4., 6.}, kTol) == false &&
            BodyQuery(timeline.Current()).MaterialAt({.5, 4., 6.}, kTol) == true,
        "retained query");
    Require(
        query.Contains(1, {2., 4., 5.}, kTol) == false &&
            query.Contains(1, {1., 4., 5.}, kTol) == true && !query.Contains(90, {}, kTol) &&
            query.MaterialAt({1., 4., 2.}, kTol) == std::nullopt &&
            query.MaterialAt({2., 4., 2.}, kTol) == false,
        "hole boundary");
    const auto wall = query.Ray({-2., 4., 2.}, 3. * x, kTol);
    Require(
        wall && wall->size() == 6 && query.FacesAt({0., 0., 0.}, kTol)->size() == 3,
        "all hole hits");
    const std::array<double, 6> distances{2., 3., 5., 7., 10., 11.};
    for (std::size_t i = 0; i < distances.size(); ++i) {
        const auto& h  = wall->at(i);
        const auto  uv = query.FaceUV(h.face_, h.point_, kTol);
        Require(
            uv && glm::distance(*base.Shell().FacePoint(h.face_, *uv), h.point_) < kTol &&
                h.distance_ == distances[i] &&
                glm::distance(*query.FaceNormal(h.face_, *uv), i % 2 ? x : -x) < kTol,
            "ordered normals");
    }
    Require(
        query.Ray({-2., 4., 2.}, x, kTol, 2.)->size() == 1 &&
            query.Ray({-2., 4., 2.}, x, kTol, 1.99)->empty() && !query.Ray({}, {}, kTol) &&
            !query.Ray({}, x, -1.) && !query.Ray({}, x, kTol, NAN),
        "ray limits");
    Require(
        !query.MaterialAt({NAN, 1., 2.}, kTol) && !query.EdgeInterval(1000) &&
            !query.EdgeAt(2, -.1) && !query.EdgePoints(2, -.1) && !query.FacesAt({}, -1.) &&
            !query.ClosestInBallKnown({}, 0., kTol),
        "invalid query");
    Require(
        query.SharpConvexEdges(.2, kTol).size() == 28 && query.SharpConvexEdges(2., kTol).empty(),
        "convex perimeter");
    const auto ball = query.ClosestInBallKnown({1.25, 3., 2.}, .26, kTol);
    Require(
        ball && ball->second.empty() && ball->first && ball->first->distance_ == .25 &&
            !query.ClosestInBallKnown({1.25, 3., 2.}, .25, kTol)->first,
        "strict ball");
    const auto slice      = query.VSpans(1, 2.);
    const auto wallSample = query.Sample(2, {.7, .25});
    Require(
        slice && slice->size() == 2 && slice->front() == glm::dvec2(0., 1.) &&
            slice->back() == glm::dvec2(7., 8.),
        "trim through opening");
    Require(
        query.VSpans(1, 1.) == slice && query.VSpans(1, 9.1)->empty() && !query.VSpans(1, NAN),
        "trim endpoint semantics");
    Require(
        wallSample && wallSample->jacobian_ == 45. && wallSample->normal_ == -y &&
            !query.Sample(2, {1.1, 0.}),
        "wall area scale");
    Require(
        query.BoundarySamples(1, 3)->size() == 36 && !query.BoundarySamples(1, 1) &&
            !query.BoundarySamples(2, 258),
        "boundary sampling limits");
    const BodyQuery round(Tube(4., 2., 5.));
    const auto      ring = round.VSpans(1, 0.), side = round.VSpans(4, 1.);
    Require(
        ring && ring->size() == 2 && ring->front() == glm::dvec2(-4., -2.) &&
            ring->back() == glm::dvec2(2., 4.) && round.VSpans(1, 2.)->size() == 1 &&
            round.VSpans(1, 4.)->empty(),
        "annular section");
    Require(
        side && side->size() == 1 && side->front() == glm::dvec2(0., 5.) &&
            round.BoundarySamples(4, 8)->size() == 32,
        "half-wall domain");
    const auto inner = round.Sample(4, {.5, 2.});
    Require(
        inner && inner->jacobian_ > 0. &&
            std::abs(glm::dot(inner->normal_, inner->point_) + 2.) < kTol,
        "bore jacobian");
    const auto bore = round.Ray({-7., 1., 2.}, x, kTol);
    Require(
        bore && bore->size() == 4 && round.MaterialAt({1., 1., 2.}, kTol) == false &&
            round.MaterialAt({3., 1., 2.}, kTol) == true,
        "annulus");
    for (const auto& h : *bore) {
        const auto n = round.OutwardNormal(h.face_, h.point_, kTol);
        Require(n && (glm::dot(*n, h.point_) > 0.) == (h.face_ < 4), "inner wall normal");
    }
    Require(
        round.Ray({-7., 0., 2.}, x, kTol)->size() == 8 &&
            round.Ray({-7., 4., 2.}, x, kTol)->size() == 1 &&
            round.Ray({-7., 4.001, 2.}, x, kTol)->empty(),
        "seam and tangent");
    Require(
        round.Ray({0., 0., -1.}, z, kTol)->empty() && round.SharpConvexEdges(.2, kTol).size() == 8,
        "seam exclusion");
    for (std::size_t i = 0; i < round.Snapshot().Shell().edges_.size(); ++i) {
        const auto samples = round.EdgePoints(i, .002);
        Require(samples && samples->size() >= 2, "arc samples");
        for (const auto& [s, p] : *samples) {
            Require(glm::distance(p, round.EdgeAt(i, s)->first) < 1.e-12, "native edge parameters");
        }
    }
    const auto      box = Box({4., 5., 6.});
    const BodyQuery simple(box);
    const auto      remote = simple.RayKnown({-1.e16, 1., 2.}, x, kTol);
    Require(
        remote && remote->second && !simple.Ray({-1.e16, 1., 2.}, x, kTol),
        "unresolved remote ray");
    const auto shallow = simple.Ray({-1.e-16, 1., 2.}, {1.e-16, 1., 0.}, 0.);
    Require(
        shallow && shallow->size() == 2 && std::abs(shallow->front().distance_ - 1.) < 1.e-12,
        "near parallel entry");
    const std::array<EdgeSpan, 1> sub{{{0, {.25, .75}}}};
    Require(
        simple.PointNearEdges(sub, simple.EdgeAt(0, .5)->first, .01) &&
            !simple.PointNearEdges(sub, simple.EdgeAt(0, .01)->first, .01),
        "bounded edge span");
    for (int i = 0; i < 128; ++i) {
        const double theta = .037 * i;
        const Point  u = std::cos(theta) * x + std::sin(theta) * z, v = y, w = glm::cross(u, v),
                    o{1000. + i, 42., -131.};
        const BodyQuery cone(Frustum(4., 2., 6., {o, u, v}));
        const auto      line = cone.Ray(o + 3. * w + 6. * v, -v, kTol);
        Require(
            line && line->size() == 2 && std::abs(line->front().distance_ - 3.) < kTol &&
                std::abs(line->back().distance_ - 9.) < kTol,
            "placed cone ray");
        const auto foot = cone.ClosestInBallKnown(o + 3. * w + 4. * v, 2., kTol);
        Require(
            foot && foot->first && std::abs(foot->first->distance_ - 3. / std::sqrt(10.)) < kTol,
            "cone meridian");
        frame.frame_ = {o, u, v};
        const BodyQuery rotated(Extrude(frame, -5.));
        const auto      center = o + .5 * u + 4. * v - 2. * w;
        Require(rotated.MaterialAt(center, kTol) == true, "tilted interior");
        Require(rotated.MaterialAt(center, 0.) == true, "tilted zero tolerance");
        Require(rotated.MaterialAt(center + 1.5 * u, kTol) == false, "tilted hole");
    }
}

/**
 * @brief Checks isometry, winding, failure categories and retained exact edges.
 */
void CheckNeutralSheets() {
    constexpr double kPi = std::numbers::pi;
    const Point      x{1., 0., 0.}, y{0., 1., 0.}, z{0., 0., 1.};
    DevelopError     reason{};
    Require(
        !SheetChart::From(Surface{}, 0., &reason) && reason == DevelopError::UNSUPPORTED,
        "empty sheet");
    Require(
        !SheetChart::Plane({{}, x, x}, 0., &reason) && reason == DevelopError::FRAME,
        "parallel sheet axes");
    Require(
        !SheetChart::Cylinder(2., -2., {}, &reason) && reason == DevelopError::RADIUS,
        "collapsed offset radius");
    Require(
        !SheetChart::Cone(2., .5 * kPi, 0., {}, &reason) && reason == DevelopError::HALF_ANGLE,
        "vertical half angle");
    const auto apex = SheetChart::Cone(0., .5);
    Require(
        apex && apex->Point({1., 0.}) == glm::dvec2{} && !apex->Param({}, 0., &reason) &&
            reason == DevelopError::APEX && !apex->Point({0., -1.}),
        "apex orientation");
    const auto plane = Surface::Plane({
        {3., 4., 5.},
        x * 2., y * 3. + x
    });
    Require(!SurfaceProjector(plane).Project({5., 4., 105.}, 1.e-7), "distant plane projection");
    const auto planar = SheetChart::From(plane, 1.);
    Require(
        planar && planar->Lift({1., 1.}) == Point(6., 7., 6.) &&
            planar->Point({1., 1.}) == glm::dvec2(3., 3.),
        "skew sheet lift");
    const std::array paths{
        Curve::Line({0., .5, 0.}, {2. * kPi, .5, 0.}).value(),
        Curve::Line({2. * kPi, .5, 0.}, {2. * kPi, 2., 0.}).value(),
        Curve::Line({2. * kPi, 2., 0.}, {0., .5, 0.}).value()};
    for (double top : {1., 3., 7.}) {
        const auto surface = Surface::Axial({
            AxialKind::LINEAR, 3., top, 4., {5., -6., 3.},
                y, z
        });
        const auto chart   = SheetChart::From(surface, .25, &reason);
        Require(chart && reason == DevelopError::NONE, "native axial chart");
        const auto edges = FlattenCurves(*chart, paths, 1.e-6, &reason);
        Require(
            edges && edges->size() == 3 && std::holds_alternative<PlanarLine>((*edges)[1]),
            "exact generator");
        if (top == 3.) {
            const auto line = std::get<PlanarLine>(edges->front());
            Require(
                std::abs(glm::distance(line[0], line[1]) - 6.5 * kPi) < 1.e-12,
                "neutral circumference");
        } else {
            const auto  arc   = std::get<CircularArc>(edges->front());
            const auto& spans = std::get<std::vector<FlatSpan>>(edges->back());
            Require(arc.sweep_ * (top - 3.) < 0. && spans.size() > 1, "signed unrolling");
            Require(
                !FlattenCurves(*chart, paths, 1.e-22, &reason) &&
                    reason == DevelopError::NOT_CERTIFIED,
                "atomic development budget");
        }
        for (int i = 0; i <= 128; ++i) {
            const glm::dvec2 uv(i * kPi / 64., .5 + i / 96.);
            const auto       chartPoint = chart->Point(uv).value();
            const auto       jacobian   = chart->Jacobian(uv).value();
            const auto       jet        = surface.Jet(uv.x, uv.y, 1).value();
            const auto       neutral    = jet.point_ + .25 * jet.Normal().value();
            Require(
                glm::distance(chart->Lift(uv).value(), neutral) < 1.e-12 &&
                    glm::distance(chart->Param(chartPoint, uv.x).value(), uv) < 1.e-12,
                "sheet parameter round trip");
            Require(
                glm::determinant(jacobian) > 0. &&
                    std::abs(glm::dot(jacobian[0], jacobian[1])) < 1.e-12,
                "sheet orientation");
            for (int axis = 0; axis < 2; ++axis) {
                glm::dvec2 step{};
                step[axis] = 1.e-5;
                const auto tangent =
                    (chart->Lift(uv + step).value() - chart->Lift(uv - step).value()) / 2.e-5;
                Require(
                    std::abs(glm::length(tangent) - glm::length(jacobian[axis])) < 1.e-8,
                    "neutral metric");
            }
        }
    }
    const auto spatial = Curve::Line(x, z).value();
    Require(
        !FlattenCurves(*planar, {&spatial, 1}, .1, &reason) && reason == DevelopError::UNSUPPORTED,
        "spatial trim refusal");
    const auto rational = Surface::CylinderPatch({}, 2., {0., 2.}, {0., 3.});
    Require(
        rational && rational.ControlNet() && !SheetChart::From(rational),
        "rational coordinates differ from angles");
}

/**
 * @brief Measures spline jets and conical cubic error against direct evaluations through degree
 * sixteen.
 */
void CheckDevelopedSplines() {
    const auto  chart   = SheetChart::Cone(3., -.41, .05).value();
    std::size_t checked = 0;
    for (unsigned degree = 1; degree <= 16; ++degree) {
        const auto              basis = Basis::Uniform(degree, degree + 3).value();
        std::vector<glm::dvec4> net;
        for (std::size_t j = 0; j < basis.Count(); ++j) {
            const double s = static_cast<double>(j) / static_cast<double>(basis.Count() - 1);
            const double w = 1. + .1 * std::sin(7. * s);
            net.emplace_back(2. * s * w, std::sin(4. * s) * w, 0., w);
        }
        const auto spline = Curve::Create(basis, net).value();
        const auto pieces = SmoothPieces(std::cref(spline), {.13, .83});
        Require(pieces && pieces->size() == 3, "trimmed smooth pieces");
        for (const auto& piece : *pieces) {
            const auto range = piece.Span();
            for (int j = 0; j <= 16; ++j) {
                const double t    = std::lerp(range.x, range.y, j / 16.);
                const auto   jet  = spline.Jet(t, 4, j == 16).value();
                const auto [p, d] = piece.At(t).value();
                Require(
                    glm::distance(p, jet[0]) <= piece.Slack() + 1.e-13 &&
                        glm::distance(d, jet[1]) <= 1.e-10,
                    "smooth point and derivative");
                for (unsigned k = 1; k <= 4; ++k) {
                    Require(
                        glm::length(jet[k]) <= piece.Rates()[k - 1] * (1. + 1.e-10) + 1.e-9,
                        "smooth rate enclosure");
                }
            }
        }
        const auto result = FlattenCurves(chart, {&spline, 1}, 1.e-4);
        Require(result && result->size() == 1, "conical NURBS development");
        double cursor = 0.;
        for (const auto& span : std::get<std::vector<FlatSpan>>(result->front())) {
            Require(
                span.range_.x == cursor && span.range_.y > cursor && span.bound_ <= 1.e-4,
                "cubic coverage");
            cursor                      = span.range_.y;
            const SketchSegment segment = span.controls_;
            for (unsigned j = 0; j <= 32; ++j) {
                const double u = j / 32., t = std::lerp(span.range_.x, span.range_.y, u);
                const auto   uv = glm::dvec2(spline.Point(t).value());
                Require(
                    glm::distance(chart.Point(uv).value(), SegmentPoint(segment, u).value()) <=
                        span.bound_ + 1.e-12,
                    "cubic error allowance");
                ++checked;
            }
        }
        Require(cursor == 1., "complete cubic coverage");
        net.front().w      = -1.;
        const auto invalid = Curve::Create(basis, net).value();
        Require(
            !SmoothPieces(std::cref(invalid), {0., 1.}) &&
                !FlattenCurves(chart, {&invalid, 1}, .01),
            "unsafe weights");
    }
    Require(checked >= 16 * 33, "missing spline trials");
    Require(
        !HermiteNodes([](double, double) { return std::optional<double>{}; }, {0., 1.}, .1),
        "unresolved Hermite split");
    const auto nodes = HermiteNodes(
        [](double a, double b) -> std::optional<double> {
            if (b - a > .25) {
                return {};
            }
            return 0.;
        },
        {0., 1.},
        0.);
    Require(nodes && *nodes == std::vector<double>{0., .25, .5, .75, 1.}, "subdivision request");
    const std::array<Point, 4> chain{Point{}, Point{}, Point(1., 0., 0.), Point(1., 3., 0.)};
    const auto                 stations = PointFrames(chain, {0., 0., 2.}, 5);
    Require(
        stations && (*stations)[2].point_ == Point(1., 1., 0.) &&
            (*stations)[2].leave_ == Point(0., 0., 2.),
        "equal distances");
    SectionRefusal    reason{};
    const SpatialLine closed{Point{}, Point(1.e-5, 0., 0.)};
    Require(
        !OpenSectionTurns({&closed, 1}, &reason) && reason == SectionRefusal::CLOSED,
        "closed section diagnostics");
    Require(
        ZoneToleranceForSize(500.) == 1.e-5 && ZoneToleranceForSize(500.01) == 1.e-4,
        "scale boundary");
}

/**
 * @brief Verifies numeric rejection, dimensional scaling and reusable solve state.
 */
void CheckAffine() {
    constexpr double kPi = std::numbers::pi;
    const Point      x(1., 0., 0.), y(0., 1., 0.), z(0., 0., 1.);
    const auto       turn = ComposeTurn({x, .5 * kPi}, {y, .5 * kPi});
    Require(
        turn && glm::distance(turn->axis_, glm::normalize(x + y - z)) < 1.e-14 &&
            std::abs(turn->angle_ - 2. * kPi / 3.) < 1.e-14,
        "world turn order");
    const auto tiny = TurnBetween(1.e-12 * x, 1.e-12 * y);
    Require(
        tiny && tiny->axis_ == z && std::abs(tiny->angle_ - .5 * kPi) < 1.e-14,
        "scale independent turn");
    for (double factor : {1.e-200, 1.e200}) {
        const auto scale   = Scaling({}, factor);
        const auto inverse = Inverse(*scale);
        Require(inverse && std::abs((*inverse)[0].x * factor - 1.) < 1.e-14, "extreme inverse");
    }
    glm::dmat4 m(1.);
    m[0].x = -1.;
    Require(IsRigid(m, 1.e-9, 1.e-12), "rigid reflection");
    m[0].x = 1.e-11;
    Require(!Inverse(m) && InverseUnchecked(m), "anisotropy distinction");
    m[0].x = 0.;
    AxisRefusal error{};
    Require(
        !InverseUnchecked(m) && !AlongOwnAxes(m, x, &error) && error == AxisRefusal::FLAT_MAP,
        "collapsed frame");
    m    = glm::dmat4(1.);
    m[3] = glm::dvec4(1., 2., 3., 1.);
    Require(
        SquarePlaneOffset(m, z, z, z, &error) == 4. && error == AxisRefusal::NONE &&
            !SquarePlaneOffset(m, z, x, z),
        "plane projection");
    m[0].w = .25;
    Require(!Inverse(m) && !IsRigid(m, 1.e-9, 1.e-12), "perspective matrix");

    const std::array entries{0., 2., 1., 1., 2., 0.};
    auto             rows = entries;
    const auto       lu   = BandedFactor::Create(2, 1, rows, 1.e-9);
    rows.fill(0.);
    Require(lu && !BandedFactor::Create(2, 1, rows, 1.e-9), "factor owns its matrix");
    const auto a = lu->Solve(std::array{5., 4.}), b = lu->Solve(std::array{4., 5.});
    Require(
        a && b && *a == std::vector<double>{2., 1.} && *b == std::vector<double>{1., 2.},
        "multiple right sides");
    const double bad = std::numeric_limits<double>::infinity();
    Require(
        !lu->Solve(std::array{bad, 1.}) && !lu->Solve({}) &&
            !BandedFactor::Create(1, 1, std::array{bad, 1., 0.}, 1.e-9) &&
            !BandedFactor::Create(1, std::numeric_limits<std::size_t>::max(), {}, 1.e-9),
        "invalid band inputs");
    const auto small = SolveBanded(1, 0, std::array{1.e-13}, std::array{2.e-13}, 1.e-10);
    Require(small && std::abs(small->front() - 2.) < 1.e-14, "one relative pivot");
    const auto ordered = SolveBanded(
        3,
        2,
        std::array{
            0.,
            0.,
            0.2799050098389356,
            0.06593437875753601,
            -0.0210253001322662,
            0.,
            -0.035748762609955034,
            0.28624628578298716,
            0.09812090001160434,
            0.,
            0.018751201064718104,
            0.04330660282680337,
            0.24915672268526048,
            0.,
            0.},
        std::array{0.10979173923205611, 0.07489891133937246, -0.08043802304763066},
        1.e-10);
    Require(
        ordered &&
            *ordered ==
                std::vector<double>{0.25783690373913792, 0.43722645571374946, -0.41824104126682887},
        "SMLib packed LU summation");
    Require(
        !SolveBanded(
            1, 0, std::array{1.}, std::array{std::numeric_limits<double>::min()}, 5.e-10) &&
            !SolveBanded(
                1, 0, std::array{1.}, std::array{std::numeric_limits<double>::max()}, 2.e-9),
        "division range at both limits");
}

/**
 * @brief Checks prescribed and inferred endpoint derivatives and invalid fit rejection.
 */
void CheckEndFits() {
    using Pole = glm::dvec4;
    std::array homogeneous{
        Pole(0., 0., 0., 1.),
        Pole(0., 0., 0., 2.),
        Pole(0., 0., 0., 5.),
        Pole(0., 1., 0., 1.),
        Pole(0., 1., 0., 2.),
        Pole(0., 1., 0., 5.)};
    const auto row = std::span(homogeneous).first(3);
    for (auto mode :
         {Parameterization::UNIFORM,
          Parameterization::CHORD_LENGTH,
          Parameterization::CENTRIPETAL}) {
        const double expected = mode == Parameterization::UNIFORM ? .5
                                : mode == Parameterization::CHORD_LENGTH
                                    ? .25
                                    : 1. / (1. + std::sqrt(3.));
        const auto   values   = CurveParameters(row, mode);
        const auto   axes     = SurfaceParameters(homogeneous, 3, 2, mode);
        Require(
            values && axes && (*values)[1] == expected && (*axes)[0] == *values &&
                (*axes)[1].front() == 0. && (*axes)[1].back() == 1.,
            "homogeneous chord includes the fourth component");
    }
    homogeneous[0].w = std::numeric_limits<double>::infinity();
    Require(
        !CurveParameters(row) && !SurfaceParameters(homogeneous, 3, 2),
        "nonfinite homogeneous weight");

    const Point      a(2., 3., 0.), b(2., -3., 0.);
    const std::array points{
        Point(0., 0., 0.), Point(1., 1., 0.), Point(2., 1., 0.), Point(3., 0., 0.)};
    const auto original = points;
    for (auto mode :
         {Parameterization::UNIFORM,
          Parameterization::CHORD_LENGTH,
          Parameterization::CENTRIPETAL}) {
        const auto parameters = CurveParameters(points, mode).value();
        const auto curve      = InterpolateWithDerivatives(points, a, b, 3, mode);
        const auto directed   = InterpolateWithTangents(points, a, b, 3, mode);
        const auto estimated  = InterpolateWithDerivatives(points, {}, {}, 3, mode);
        const auto length     = 1. + 2. * std::sqrt(2.);
        Require(
            curve && directed && estimated &&
                IsInterpolationWithin(*curve, parameters, points, 1.e-11) &&
                IsInterpolationWithin(*estimated, parameters, points, 1.e-11) &&
                glm::distance(curve->Jet(0., 1).value()[1], a) < 1.e-12 &&
                glm::distance(curve->Jet(1., 1).value()[1], b) < 1.e-12 &&
                glm::distance(directed->Jet(1., 1).value()[1], glm::normalize(b) * length) <
                    1.e-12 &&
                std::abs(glm::length(estimated->Jet(0., 1).value()[1]) - length) < 1.e-12,
            "automatic endpoint interpolation");
    }

    const std::array t{-2., -1., .25, 3.};
    for (auto side : {CurveEnds::START, CurveEnds::END, CurveEnds::BOTH}) {
        const auto              space = EndInterpolationBasis(t, 3, side).value();
        const InterpolationAxis axis{space, t};
        const auto              single = side == CurveEnds::START ? a : b;
        const auto              curve  = side == CurveEnds::BOTH
                                             ? InterpolateWithDerivativesAt(points, axis, a, b)
                                             : InterpolateWithDerivativeAt(points, axis, side, single);
        Require(
            curve && IsInterpolationWithin(*curve, t, points, 1.e-11) &&
                (side == CurveEnds::END ||
                 glm::distance(curve->Jet(t.front(), 1).value()[1], a) < 1.e-12) &&
                (side == CurveEnds::START ||
                 glm::distance(curve->Jet(t.back(), 1).value()[1], b) < 1.e-12),
            "nonunit endpoint constraints");
        std::array<glm::dvec4, 4> weighted;
        for (unsigned i = 0; i < points.size(); ++i) {
            weighted[i] = glm::dvec4(points[i], 1.) * 2.;
        }
        const auto fit =
            side == CurveEnds::BOTH
                ? InterpolateWithDerivativesAt(
                      weighted, axis, glm::dvec4(2. * a, 0.), glm::dvec4(2. * b, 0.))
                : InterpolateWithDerivativeAt(weighted, axis, side, glm::dvec4(2. * single, 0.));
        Require(
            fit && IsInterpolationWithin(*fit, t, weighted, 1.e-11) &&
                IsInterpolationWithin(*fit, t, points, 1.e-11),
            "weighted endpoint equations");
        weighted[1].z += .01;
        Require(
            !IsInterpolationWithin(*fit, t, weighted, 1.e-5) &&
                !InterpolateWithDerivativeAt(points, axis, CurveEnds::BOTH, a),
            "displaced interpolation or invalid side");
    }

    const auto repeated = std::array{points[0], points[0], points[2]};
    const auto linear   = InterpolateLinear(repeated);
    Require(
        linear && linear->knots_ == std::vector<double>({0., 0., 0., 1., 1.}) &&
            !InterpolateCurve(repeated, 1) && !InterpolateWithDerivatives(repeated, {}, b) &&
            !InterpolateWithDerivatives(points, a, b, 1) &&
            !EndInterpolationBasis(std::array{0., 1., .5}, 3) && !EndInterpolationBasis(t, 6) &&
            points == original,
        "unchecked linear record or invalid endpoint input");
    const std::array stations{0., .25, .75, 1.};
    const auto       left  = Basis::Adopt(2, {0., 0., 0., .25, 1., 1., 1.}).value();
    const auto       right = Basis::Adopt(2, {0., 0., 0., .75, 1., 1., 1.}).value();
    const auto       valid = InterpolateCurveAt(points, {right, stations});
    Require(
        !InterpolateCurveAt(points, {left, stations}) && valid &&
            IsInterpolationWithin(*valid, stations, points, 1.e-12) &&
            !IsInterpolationWithin(*valid, stations, points, -1.),
        "NL_LEFT at an interior interpolation knot");
}

/**
 * @brief Checks global curve and grid interpolation at the input stations.
 */
void CheckInterpolation() {
    std::array<Point, 20> samples;
    for (unsigned j = 0; j < 4; ++j) {
        for (unsigned i = 0; i < 5; ++i) {
            samples[5 * j + i] = {double(i * i), double(j), double(i * j + i + j * j)};
        }
    }
    const auto line = std::span(samples).first(5);
    for (const auto mode :
         {Parameterization::UNIFORM,
          Parameterization::CHORD_LENGTH,
          Parameterization::CENTRIPETAL}) {
        const auto t     = CurveParameters(line, mode);
        const auto uv    = SurfaceParameters(samples, 5, 4, mode);
        const auto curve = InterpolateCurve(line, 3, mode);
        const auto patch = InterpolateSurface(samples, 5, 4, 3, 2, mode);
        Require(t && uv && curve && patch.ControlNet(), "automatic interpolation");
        for (unsigned i = 0; i < 5; ++i) {
            Require(glm::distance(curve->Point((*t)[i]).value(), line[i]) < 1.e-12, "curve sample");
            for (unsigned j = 0; j < 4; ++j) {
                const auto point = patch.Point((*uv)[0][i], (*uv)[1][j]);
                Require(
                    point && glm::distance(*point, samples[j * 5 + i]) < 1.e-12,
                    "U-fast grid sample");
            }
        }
    }
    const auto                space = Basis::Uniform(2).value();
    const std::array          t{0., .25, 1.};
    const InterpolationAxis   axis{space, t};
    std::array<glm::dvec4, 9> weighted;
    for (unsigned i = 0; i < weighted.size(); ++i) {
        weighted[i] = glm::dvec4(samples[i], 1.) * (1. + .05 * i);
    }
    const auto curve = InterpolateCurveAt(std::span(weighted).first(3), axis);
    const auto patch = InterpolateSurfaceAt(weighted, axis, axis);
    Require(
        curve && glm::distance(curve->Point(.25).value(), line[1]) < 1.e-12 && patch.ControlNet() &&
            glm::distance(patch.Point(.25, .25).value(), samples[4]) < 1.e-12,
        "weighted stations");
    const std::array<Point, 4> flat{};
    const std::array           repeated{line[0], line[0], line[2]};
    const std::array           reverse{0., -.25, 1.};
    Require(
        !InterpolateCurve(line, 5) && !InterpolateCurve(flat) && !InterpolateCurve(repeated, 1) &&
            !InterpolateCurveAt(line.first(3), {space, reverse}) &&
            !InterpolateCurveAt(line, axis) && !InterpolateSurface(samples, 4, 4) &&
            !InterpolateSurface(flat, 2, 2, 1, 1) && !InterpolateSurfaceAt(samples, axis, axis),
        "invalid interpolation input");
}

/**
 * @brief Checks analytic supports separately from trimmed contacts and unresolved boundaries.
 */
void CheckProfile() {
    using UV                               = glm::dvec2;
    constexpr double                   kPi = std::numbers::pi;
    const std::array<SketchSegment, 1> disk{
        CircularArc{{}, 1., 0., 2. * kPi}
    };
    const std::array<SketchSegment, 2> halves{
        CircularArc{{}, 1.,   0., -kPi},
        CircularArc{{}, 1., -kPi, -kPi}
    };
    Require(
        LoopPlacement(disk, halves, 1.e-8) == LoopRelation::COINCIDENT &&
            LoopHolds(disk, {}) == true && LoopHolds(disk, {2., 0.}) == false &&
            !LoopHolds(disk, {1., 0.}),
        "circle containment");
    const std::array<SketchSegment, 1> remote{
        PlanarLine{UV(3., 1.), UV(5., 1.)}
    };
    const auto area = LoopSignedArea(halves);
    Require(
        area && std::abs(area->value_ + kPi) <= area->bound_ &&
            LoopCrossesItself(halves, 1.e-8) == false,
        "clockwise area and joints");
    const std::array<SketchSegment, 4> bow{
        PlanarLine{UV(-1., -1.),  UV(1.,  1.)},
        PlanarLine{ UV(1.,  1.),  UV(1., -1.)},
        PlanarLine{ UV(1., -1.), UV(-1.,  1.)},
        PlanarLine{UV(-1.,  1.), UV(-1., -1.)}
    };
    Require(
        LoopCrossesItself(bow, 1.e-8) == true && LoopSignedArea(bow)->value_ == 0.,
        "crossing cancels signed area");
    const auto hits = SegmentCrossings(remote.front(), disk.front());
    Require(
        hits.count_ == 2 && hits.points_[0] == hits.points_[1] &&
            LoopDistance(remote, disk, 1.e-9).value_or(0.) > 2.,
        "tangent outside trim");
    const std::array<SketchSegment, 1> arch{
        ConicSegment{{0., 0.}, {1., 2.}, {2., 0.}, .5}
    };
    const auto extent = RegionExtentAlong(arch, {0., 1.}, 1.e-10);
    Require(
        extent && std::abs(extent->y - 2. / 3.) < 1.e-10 && LoopHolds(arch, {1., .3}) == true &&
            !LoopPlacement(arch, disk, 1.e-8) && !RegionExtentAlong(arch, {0., 2.}, 1.e-8),
        "rational arch");
    const PlanarCubic curve{UV(0., 0.), UV(1., 2.), UV(2., 2.), UV(3., 0.)};
    PlanarCubic       part{UV(1.5, 1.5), UV(1., 1.5), UV(.5, 1.), UV(0.)};
    Require(CubicContains(curve, part), "reverse cubic");
    part[1].x += 1.e-5;
    Require(
        !CubicContains(curve, part) && !SegmentPoint(std::span<const UV>{}, .5),
        "unverified cubic");
}

/**
 * @brief Verifies incidence, orientation, threshold decisions and exact endpoint choices.
 */
void CheckSketchArcs() {
    using UV             = glm::dvec2;
    constexpr double kPi = std::numbers::pi;
    const UV         a(1., 0.), b(0., 1.);
    Require(
        !UnitBetween({}, {1.e-9, 0.}) && UnitBetween({}, {2.e-9, 0.}) == a &&
            LeftNormalBetween({}, a) == b,
        "direction threshold");
    Require(
        !Circumcenter(
            {-.6684777076707284, -64.50886866237838},
            {-82.43262212326701, 83.18439048358093},
            {-82.43262212326701, 83.18439048358093}),
        "repeated vertices must not form a circle");
    Require(
        !TangentArcCenter(a, b, {}) && !IsSquareToRadius({}, a, {}) && !OnLine(a, {}, {}, 1.) &&
            !JointTurn(a, {}),
        "missing tangent");
    const auto tangent = TangentArcCenter(a, b, b);
    Require(
        tangent && tangent->center_ == UV{} && tangent->radius_ == 1. &&
            IsSquareToRadius({}, a, b) && OnLine({1., 2.}, a, b, 0.),
        "tangent circle");
    Require(
        BisectorCenter(-a, a, {8., 2.}) == UV(0., 2.) && JointTurn(a, -a) == kPi,
        "bisector and cusp");
    const auto minor = ThreePointCircle(a, b, UV(std::sqrt(.5)));
    const auto major = ThreePointCircle(a, b, -a);
    Require(
        minor && major && std::abs(minor->sweep_ - .5 * kPi) < 1.e-13 &&
            std::abs(major->sweep_ + 1.5 * kPi) < 1.e-13,
        "directed circle through pick");
    const auto placed = SegCurve(*major);
    Require(placed.has_value(), "place signed major arc");
    const auto spline = SegmentSpline(*placed);
    Require(
        spline && glm::distance(spline->Point(1.).value(), Point(0., 1., 0.)) < 1.e-12,
        "major arc endpoint after placement");
    Require(
        !ArcThirdPoint(-a, a, b, .5) && !ArcThirdPoint(-a, a, b, 1., 2. * kPi) &&
            !ArcThirdPoint(-a, a, b),
        "unavailable arc");
    const auto sag = ArcThirdPoint(-a, a, b, 1.e12);
    Require(sag && std::abs(sag->y - 5.e-13) < 1.e-26, "flat arc sagitta");
    const auto side = LeftSideAlongLine({a, -a}, {-a, a}, 0.);
    Require(
        side && !*side && !LeftSideAlongLine({a, b}, {-a, a}, 0.),
        "reversed line versus unrelated");
    Require(
        LeftSideInsideCircle(*major, {{}, 1.}, 1.e-8) == false &&
            ShorterPieceMiddle({{}, 1.}, b, -b) == -b,
        "left side of clockwise arc");
    std::array<PlanarLine, 12> chords;
    const auto                 point = [](double t) { return UV(std::cos(t), std::sin(t)); };
    for (unsigned i = 0; i < chords.size(); ++i) {
        chords[i] = {point(kPi * i / 6.), point(kPi * (i + 1) / 6.)};
    }
    const auto circle = LinesOnCircle(chords, 1.e-11);
    Require(
        circle && std::abs(circle->radius_ - 1.) < 1.e-13 && glm::length(circle->center_) < 1.e-13,
        "circle chord recognition");
    chords[1] = {a, -a};
    Require(!LinesOnCircle(chords, 1.e-8), "long chord rejected");
    chords[1][1].y = std::numeric_limits<double>::infinity();
    Require(!LinesOnCircle(chords, 1.e-8), "nonfinite chord rejected");
}

/**
 * @brief Validates sketch frames, cross-section extrema and thin-wall seam crossings.
 */
void CheckSketchSections() {
    using UV = glm::dvec2;
    const Point     x(1., 0., 0.), y(0., 1., 0.), z(0., 0., 1.);
    const PlaneForm frame{
        {2., 3., 4.},
        y, z
    };
    Require(
        PlaneNormal(frame) == x && PlanePoint(frame, {1., 2.}) == Point(2., 4., 6.) &&
            SamePlane(frame, {frame.origin_, z, y}) &&
            !SamePlane(frame, {frame.origin_ + 2.e-6 * x, z, y}),
        "sketch support and orientation");
    const auto sample = CirclePoints(frame, 1., 0.);
    const auto arc    = ArcCirclePoints({}, {1., 0.}, frame);
    Require(sample == arc && sample[0] == frame.origin_ + y, "solver point order");
    const SectionBox                box{-x - y, x - y, x + y, y - x};
    const SectionBox                section{-x + y + z, x - y + z, x - y - z, -x + y - z};
    const std::array<SectionBox, 1> profiles{section};
    const auto                      exit = ReachThroughBox({}, x + y, profiles, box);
    Require(
        exit && std::abs(*exit - std::sqrt(2.)) < 1.e-12 && !ReachThroughBox({}, z, profiles, box),
        "two active slabs");
    const SectionBox                off{y + z, -y + z, -y - z, y - z};
    const std::array<SectionBox, 1> offsets{off};
    std::array<RoundBar, 1>         bars{
        RoundBar{-z, z, 2.}
    };
    const auto reach = ReachThroughRounds({}, x, offsets, bars, 4.);
    Require(
        reach == 2. && ReachThroughRounds({}, x, offsets, bars, .5) == .5 &&
            ReachThroughRounds({}, z, offsets, bars, 4.) == 0.,
        "round bar exits");
    bars[0].radius_ = 0.;
    Require(!ReachThroughRounds({}, x, offsets, bars, 4.), "invalid bar radius");

    const auto square = [](double w, double h) {
        return std::array{UV(-w, -h), UV(w, -h), UV(w, h), UV(-w, h)};
    };
    const auto outer = square(4., 4.), hole = square(2., 2.), island = square(.5, .5);
    const std::array<SketchLoop, 2>   shell{outer, hole};
    const std::array<SketchLoop, 1>   core{island};
    const std::array<SketchRegion, 2> regions{shell, core};
    Require(
        PathRunsInside(std::array{UV{}}, regions, .01) &&
            !PathRunsInside(std::array{UV(1., 1.), UV(1.5, 1.)}, regions, .01) &&
            !PathRunsInside(outer, regions, .01),
        "hole island and tangential path");
    const auto                        thin = square(1.e-5, 4.);
    const std::array<SketchLoop, 1>   wall{thin};
    const std::array<SketchRegion, 1> profile{wall};
    const std::array seam{UV{}, UV(1., 0.), UV(1., 5.), UV(-1., 5.), UV(-1., 0.), UV{}};
    Require(
        PathRunsInside(seam, profile, .01) &&
            !PathRunsInside(std::span(seam).first(2), profile, .01),
        "thin crossing at closed seam");

    const std::array<SketchSegment, 4> contour{
        CircularArc{    {},  1., std::numbers::pi, -std::numbers::pi},
        PlanarLine{ UV(1., 0.),            UV(1.,               2.)},
        PlanarLine{ UV(1., 2.),           UV(-1.,               2.)},
        PlanarLine{UV(-1., 2.),           UV(-1.,               0.)}
    };
    const auto flags = InsideCornerArcs(contour);
    Require(
        IsOpenSection(contour) && flags == std::vector<bool>{true, false, false, false} &&
            !IsOpenSection({}),
        "reentrant corner flags");
}

/**
 * @brief Checks plane placement, signed sweeps, conic weight and invalid sketch data.
 */
void CheckSketchPlacement() {
    constexpr double kPi = std::numbers::pi;
    const PlaneForm  plane{
         {1., 2., 3.},
         {0., 1., 0.},
         {0., 0., 1.}
    };
    const auto line = SegCurve(
        PlanarLine{
            {{1., 0.}, {0., 1.}}
    },
        plane);
    Require(line && std::get<SpatialLine>(*line).back() == Point(1., 2., 4.), "line placement");
    const auto linear = SegmentSpline(*line);
    Require(linear && linear->Point(.5) == Point(1., 2.5, 3.5), "line midpoint");
    const auto arc = SegCurve(CircularArc{{}, 2., .5 * kPi, -.5 * kPi}, plane);
    Require(arc && std::get<SpatialArc>(*arc).axis_ == Point(-1., 0., 0.), "clockwise axis");
    const auto quarter = SegmentSpline(*arc);
    Require(
        quarter && glm::distance(
                       *quarter->Point(.5),
                       plane.origin_ + Point(0., std::sqrt(2.), std::sqrt(2.))) < 1.e-13,
        "clockwise midpoint");
    const auto circle = SegCurve(CircularArc{{}, 2., .3, 2. * kPi}, plane);
    Require(circle.has_value(), "full circle");
    const auto round = SegmentSpline(*circle);
    Require(
        round && round->IsClosed() && round->Point(0.) == round->Point(1.), "exact circle seam");
    const auto conic = SegCurve(
        ConicSegment{
            {0., 0.},
            {1., 3.},
            {2., 0.},
            .5
    },
        plane);
    Require(conic && std::get<Curve>(*conic).Point(.5) == Point(1., 3., 4.), "weighted midpoint");
    std::array<glm::dvec2, 11> points{};
    for (unsigned i = 0; i < points.size(); ++i) {
        points[i]         = {double(i), double(i * i)};
        const auto placed = SegCurve(std::span<const glm::dvec2>(points).first(i + 1), plane);
        Require(bool(placed) == (i > 0 && i <= 9), "Bezier count");
        if (placed) {
            const auto& curve = std::get<Curve>(*placed);
            Require(
                curve.Space().Degree() == i && curve.Point(1.) == Point(1., 2. + i, 3. + i * i),
                "Bezier endpoint");
        }
    }
    Require(
        !SegCurve(ConicSegment{
            {},
            {},
            {},
            0.
    }) &&
            !SegCurve(CircularArc{{}, 1., 0., 0.}) &&
            !SegCurve(PlanarLine{}, PlaneForm{{}, {}, {}}) &&
            !SegmentSpline(SpatialArc{{}, {0., 0., 1.}, {2., 0., 0.}, 1., 0., 1.}),
        "invalid placed curves");
}

/**
 * @brief Tests analytic minima, endpoint clamping, cancellation and guarded termination.
 */
void CheckEllipseDistance() {
    constexpr double     kPi = std::numbers::pi;
    const SpatialEllipse ellipse{
        {},
        {3., 2.}
    };
    const glm::dvec2 range(0., 2. * kPi);
    const auto       check = [&](const EllipseTarget& target, double expected) {
        const auto pair = EllipseClosest(ellipse, range, target);
        Require(
            pair && pair->certified_ && std::abs(pair->distance_ - expected) < 1.e-11 &&
                pair->gap_ >= 0. && pair->gap_ <= 4.e-9 &&
                std::abs(glm::distance(pair->on_ellipse_, pair->on_target_) - expected) < 1.e-11,
            "ellipse pair");
    };
    check(Point{}, 2.);
    check(Point{0., 0., 1.}, std::sqrt(5.));
    check(
        SpatialLine{
            {{5., -3., 0.}, {5., 2., 0.}}
    },
        2.);
    check(
        PlaneForm{
            {4., 0., 0.},
            {0., 1., 0.},
            {0., 0., 1.}
    },
        1.);
    check(
        SpatialEllipse{
            PlaneForm{{6., 0., 0.}},
            {1., 2.}
    },
        2.);
    check(
        SpatialArc{
            {6., 0., 0.},
            {0., 0., 1.},
            {1., 0., 0.},
            1., kPi * .5, kPi * 1.5
    },
        2.);
    const auto reverse = EllipseClosest(
        SpatialEllipse{
            {},
            {2., 3.}
    },
        range,
        Point{});
    Require(reverse && reverse->distance_ == 2., "minor radius first");
    const auto clipped = EllipseClosest(ellipse, {kPi * .5, kPi}, Point{5., 0., 0.});
    Require(
        clipped && clipped->certified_ && clipped->parameter_ == kPi * .5 &&
            std::abs(clipped->distance_ - std::sqrt(29.)) < 1.e-12,
        "trim endpoint");
    const auto onTrim = EllipseClosest(ellipse, {.1, 1.}, Point{7., 0., 0.});
    Require(onTrim && onTrim->parameter_ == .1, "preserve exact trim against roundoff");
    const auto nearAxis = EllipseClosest(ellipse, range, Point{1., 1.e-20, 0.});
    Require(
        nearAxis && glm::distance(nearAxis->on_ellipse_, Point{1.8, 1.6, 0.}) < 1.e-13,
        "near axis");
    const SpatialLine edge{
        {{5., 1., 1.}, {6., 3., 4.}}
    };
    const auto limited = EllipseClosest(ellipse, range, edge, {}, 0);
    Require(limited && !limited->certified_ && limited->gap_ > 0., "incomplete minimum");
    Require(
        !EllipseClosest(
            ellipse,
            range,
            edge,
            [] {
                return true;
    }) &&
            !EllipseClosest(ellipse, {}, Point{}) &&
            !EllipseClosest(ellipse, range, SpatialEllipse{{}, {1., 0.}}) &&
            !EllipseClosest(ellipse, range, SpatialArc{{}, {1., 1., 1.}, {2., 2., 2.}, 1., 0., 1.}),
        "invalid ellipse or cancellation");
}

/**
 * @brief Checks whole-domain proofs including a known interior gap and incomplete rim input.
 */
void CheckRimGaps() {
    const auto       line  = Curve::Line(Point(0.), Point(2., 0., 0.)).value();
    const auto       left  = Curve::Line(Point(1., 0., 0.), Point(0.)).value();
    const auto       right = Curve::Line(Point(2., 0., 0.), Point(1., 0., 0.)).value();
    const glm::dvec2 unit(0., 1.);
    const std::array a{
        RimPiece{unit, line}
    };
    const std::array b{
        RimPiece{{.5, 1.},  left},
        RimPiece{{0., .5}, right}
    };
    constexpr std::size_t kBudget = 100000000;
    auto                  work    = kBudget;
    const auto            fit     = RationalRimGap(a, b, {false, true}, 1.e-7, work);
    Require(fit && fit.gap_ < 1.e-10 && work < kBudget, "reversed fitted rims");
    auto       exact = kBudget - work, shortByOne = exact - 1;
    const auto repeat = RationalRimGap(a, b, {false, true}, 1.e-7, exact);
    Require(repeat && repeat.gap_ == fit.gap_ && !exact, "incorrect remaining proof budget");
    const auto exhausted = RationalRimGap(a, b, {false, true}, 1.e-7, shortByOne);
    Require(
        exhausted.status_ == RimStatus::TOO_LARGE && std::isinf(exhausted.gap_),
        "budget failure published a gap");
    Require(
        RationalRimGap(a, b, {}, 1.e-7, work).status_ == RimStatus::UNRESOLVED,
        "opposing rays accepted");
    Require(
        RationalRimGap(a, std::span(b).first(1), {}, .1, work).status_ == RimStatus::INVALID,
        "incomplete partition");
    Require(
        RationalRimGap(a, a, {}, std::numeric_limits<double>::quiet_NaN(), work).status_ ==
            RimStatus::INVALID,
        "invalid tolerance");
    Require(
        RationalRimToNativeGap(b, line, {true, false}, 1.e-7, work).status_ == RimStatus::CERTIFIED,
        "reversed native rim");

    std::array poles{
        glm::dvec4(0., 0., 0., 1.), glm::dvec4(1., .125, 0., 1.), glm::dvec4(2., 0., 0., 1.)};
    const auto              space = Basis::Uniform(2).value();
    const RationalCurveView bow(2, space.Knots(), poles);
    const auto              tight    = RationalRimToNativeGap(a, bow, {}, .06249, work);
    const auto              accepted = RationalRimToNativeGap(a, bow, {}, .06251, work);
    Require(
        !tight && tight.status_ == RimStatus::UNRESOLVED && accepted && accepted.gap_ >= .0625 &&
            accepted.gap_ <= .06251,
        "missed interior peak or underestimated enclosure");
    for (double bad :
         {0.,
          -1.,
          std::numeric_limits<double>::infinity(),
          std::numeric_limits<double>::quiet_NaN()}) {
        poles[1].w = bad;
        Require(
            RationalRimToNativeGap(a, bow, {}, .1, work).status_ == RimStatus::INVALID,
            "invalid projective denominator");
    }
    poles[1] = glm::dvec4(std::numeric_limits<double>::max(), .125, 0., 1.);
    Require(!RationalRimToNativeGap(a, bow, {}, .1, work), "overflow accepted");
    const auto discontinuous = Basis::Adopt(1, {0., 0., .5, .5, 1., 1.}).value();
    const std::array<glm::dvec4, 4> jumps{poles[0], poles[2], poles[0], poles[2]};
    Require(
        RationalRimToNativeGap(a, {1, discontinuous.Knots(), jumps}, {}, .1, work).status_ ==
            RimStatus::INVALID,
        "discontinuity accepted");
}

/**
 * @brief Exercises storage limits, all supported degrees and exact subdivision on a rational
 * circular rim.
 */
void CheckRimLimits() {
    const auto       line = Curve::Line(Point(0.), Point(1., 0., 0.)).value();
    const std::array first{
        RimPiece{{0., 1.}, line}
    };
    std::size_t work = 100000000;
    for (unsigned degree = 1; degree <= 16; ++degree) {
        const auto raised = ElevateDegree(line, degree).value();
        const auto proof  = RationalRimToNativeGap(first, raised, {}, 1.e-7, work);
        Require(proof && proof.gap_ <= 1.e-7, "mixed degree proof");
    }

    const auto circle =
        Curve::Arc(Point(0.), Point(2., 0., 0.), Point(0., 0., 1.), 2. * std::numbers::pi, 4)
            .value();
    const std::array rim{
        RimPiece{{0., 1.}, circle}
    };
    auto       refined = circle.Insert(.073).value().Insert(.8234).value();
    const auto proof   = RationalRimToNativeGap(rim, refined, {}, 1.e-7, work);
    Require(proof && proof.gap_ < 1.e-8, "native knot insertion error");
    const std::array invalid{
        RimPiece{{0., 1.}, refined}
    };
    Require(
        RationalRimGap(invalid, rim, {}, 1.e-7, work).status_ == RimStatus::INVALID,
        "unpacked controls accepted");
    for (unsigned n : {512u, 513u}) {
        std::vector<RimPiece> parts;
        std::vector<Curve>    segments;
        segments.reserve(n);
        for (unsigned i = 0; i < n; ++i) {
            const auto lo = double(i) / n, hi = double(i + 1) / n;
            segments.push_back(Curve::Line(Point(lo, 0., 0.), Point(hi, 0., 0.)).value());
            parts.emplace_back(glm::dvec2(lo, hi), segments.back());
        }
        std::ranges::reverse(parts);
        const auto status = RationalRimGap(parts, first, {}, 1.e-8, work).status_;
        Require(
            status == (n == 512 ? RimStatus::CERTIFIED : RimStatus::INVALID),
            "rim input span limit");
    }
    const std::array breaks{
        RimPiece{{0., .5}, circle},
        RimPiece{{.5, 1.}, circle}
    };
    std::vector<RimPiece> many(129, breaks.front());
    for (unsigned i = 0; i < many.size(); ++i) {
        many[i].first = {double(i) / many.size(), double(i + 1) / many.size()};
    }
    Require(
        RationalRimGap(many, rim, {}, 1.e-8, work).status_ == RimStatus::TOO_LARGE,
        "aggregate span limit");
}

/**
 * @brief Verifies that unchecked short-span drift cannot enter the checked edit.
 * @param strict Fail on any displacement of the raw reference algorithm above the threshold.
 */
void CheckShortSpans(bool strict) {
    unsigned failed = 0, accepted = 0;
    for (unsigned d = 2; d <= 9; ++d) {
        for (double narrow : {0x1p-9, 0x1p-22, 0x1p-41}) {
            std::vector<double> k(d + 1, 0.);
            k.push_back(narrow);
            k.insert(k.end(), d, .5);
            k.push_back(1. - narrow);
            k.insert(k.end(), d + 1, 1.);
            const auto basis = Basis::Create(d, k).value();
            for (bool rational : {false, true}) {
                std::vector<glm::dvec4> poles;
                for (unsigned i = 0; i < basis.Count(); ++i) {
                    double w = rational ? 1. + .2 * (i % 4) : 1.;
                    poles.emplace_back(std::sin(i) * w, std::cos(i) * w, i * w, w);
                }
                const auto curve     = Curve::Create(basis, poles).value();
                const auto raised    = ElevateDegree(curve, d + 2);
                const auto checked   = ElevateDegreeChecked(curve, d + 2, 1.e-10);
                bool       displaced = false;
                Require(
                    raised && raised->Controls().size() == poles.size() + 8,
                    "short span degree elevation");
                for (std::size_t i = d; i < basis.Count(); ++i) {
                    if (k[i] == k[i + 1]) {
                        continue;
                    }
                    for (unsigned j = 0; j <= 256; ++j) {
                        const auto t     = std::lerp(k[i], k[i + 1], double(j) / 256.);
                        const auto point = raised->Point(t);
                        displaced |=
                            !point || !(glm::distance(curve.Point(t).value(), *point) < 1.e-10);
                    }
                }
                failed += displaced;
                accepted += bool(checked);
                // SMLib 3fd5b954 stays within tolerance on these 14 fixed inputs.
                const bool preserved = d == 2 || (narrow == 0x1p-9 && d <= 6);
                Require(!preserved || !displaced, "new short-span displacement");
                const bool certified =
                    d == 2 || (narrow == 0x1p-9 && (d <= 4 || (d == 5 && !rational)));
                Require(!certified || checked, "lost short-span certificate");
                Require(
                    !checked ||
                        (!displaced && std::ranges::equal(checked->Controls(), raised->Controls())),
                    "uncertified elevation escaped");
                if (d == 9 && narrow == 0x1p-41) {
                    const auto extension =
                        Curve::Line(curve.Point(1.).value(), Point(100., -7., 2.)).value();
                    const auto high = ElevateDegree(extension, 11).value();
                    Require(!JoinCurves(curve, high, 1.e-10), "displaced mixed-degree join");
                }
            }
        }
    }
    std::cout << "Short spans outside 1e-10: " << failed << "/48, certified " << accepted
              << "/48\n";
    Require(!strict || failed == 0, "short span displaced by degree elevation");
}

/**
 * @brief Checks elevation on rational tensor grids, mixed degrees and invalid requests.
 */
void CheckTensorElevation() {
    const auto u = Basis::Create(2, std::array{-2., -2., -2., 0., .25, .25, 1., 1., 1.}).value();
    const auto v = Basis::Uniform(3, 7).value();
    std::vector<glm::dvec4> poles;
    for (unsigned j = 0; j < v.Count(); ++j) {
        for (unsigned i = 0; i < u.Count(); ++i) {
            const double w = 1. + .25 * ((i + j) % 3);
            poles.emplace_back(w * i, w * j, w * std::sin(i + j), w);
        }
    }
    const auto  original = Surface::Nurbs(u, v, poles);
    const auto  first    = original.ElevateDegreeChecked(0, 5, 1.e-10);
    const auto  second   = first.ElevateDegreeChecked(1, 7, 1.e-10);
    const auto* result   = second.ControlNet();
    Require(
        result && result->basis_[0].Count() == 15 && result->basis_[1].Count() == 23 &&
            result->basis_[0].Degree() == 5 && result->basis_[1].Degree() == 7 &&
            original.ControlNet()->controls_ == poles,
        "tensor elevation layout");
    for (unsigned j = 0; j <= 16; ++j) {
        for (unsigned i = 0; i <= 32; ++i) {
            const auto s = -2. + 3. * double(i) / 32., t = double(j) / 16.;
            Require(
                glm::distance(original.Point(s, t).value(), second.Point(s, t).value()) < 1.e-10,
                "elevated tensor position");
        }
    }
    const auto same = original.ElevateDegree(1, 3);
    Require(
        same.ControlNet() == original.ControlNet() && !original.ElevateDegree(2, 4) &&
            !original.ElevateDegree(0, 1) && !original.ElevateDegree(1, 17) &&
            !original.ElevateDegreeChecked(0, 4, 0.) && !Surface{}.ElevateDegree(1, 5),
        "invalid tensor elevation");
    const auto cut    = Basis::Adopt(1, {0., 0., .25, .25, 1., 1.}).value();
    const auto broken = Curve::Create(cut, std::span(poles).first(4)).value();
    Require(
        !ElevateDegree(broken, 3) && !ElevateDegreeChecked(broken, 3, 1.e-7),
        "discontinuous curve elevated");
}

/**
 * @brief Exercises reduction budgets, singular weights, simple knots and edit isolation.
 */
void CheckReduction() {
    using Pole           = glm::dvec4;
    const auto quadratic = Basis::Uniform(2).value();
    for (double w : {.5, 1., 2.}) {
        const std::array controls{
            Pole(0., 0., 0., w), Pole(w, 2. * w, 0., w), Pole(2. * w, 0., 0., w)};
        const auto   source = Curve::Create(quadratic, controls).value();
        double       error  = -1.;
        const double below  = std::nextafter(1., 0.);
        Require(
            !ReduceDegreeOnce(source, below, &error) && error == w, "reduction below threshold");
        const auto reduced = ReduceDegreeOnce(source, 1., &error);
        Require(
            reduced && reduced->Space().Degree() == 1 && error == w &&
                reduced->Controls().front() == controls.front() &&
                reduced->Controls().back() == controls.back(),
            "reduction threshold");
        const auto retained = ReduceDegree(source, below);
        const auto accepted = ReduceDegreeChecked(source, 2.1);
        Require(
            retained && retained->Space().Degree() == 2 && accepted &&
                accepted->Space().Degree() == 1 && std::ranges::equal(source.Controls(), controls),
            "reduction changed original");
        Require(
            !ReduceDegreeOnce(*accepted, 1.) && !ReduceDegree(source, -1.) &&
                !ReduceDegreeOnceChecked(source, 0.) &&
                !ReduceDegreeChecked(source, std::numeric_limits<double>::infinity()),
            "invalid reduction budget or degree");
    }

    /*
     * An unconstrained cubic reduction may have a negative middle weight.
     * The raw reference candidate is retained only for verification.
     */
    const auto       cubic = Basis::Uniform(3).value();
    const std::array weighted{
        Pole(0., 0., 0., 1.), Pole(.1, 0., 0., .1), Pole(.2, 0., 0., .1), Pole(3., 0., 0., 1.)};
    const auto rational = Curve::Create(cubic, weighted).value();
    const auto raw      = ReduceDegreeOnce(rational, 100.);
    Require(
        raw && raw->Controls()[1].w < 0. && !ReduceDegreeOnceChecked(rational, 100.) &&
            !ReduceDegreeChecked(rational, 100.),
        "unsafe reduced weight");

    /*
     * The lower curve omits all simple breaks. Every original interval
     * must still be included in the Cartesian certificate.
     */
    const auto        breaks = Basis::Uniform(2, 129).value();
    std::vector<Pole> net(breaks.Count());
    for (std::size_t i = 0; i < net.size(); ++i) {
        const auto knots = breaks.Knots();
        net[i]           = Pole((knots[i + 1] + knots[i + 2]) * .5, 1., 0., 1.);
    }
    const auto line   = Curve::Create(breaks, net).value();
    const auto simple = ReduceDegreeOnceChecked(line, 1.e-10);
    Require(
        simple && simple->Controls().size() == 2 && simple->Point(.5) == Point(.5, 1., 0.),
        "removed simple knots");
    const auto raised   = ElevateDegree(line, 5).value();
    const auto repeated = ReduceDegreeChecked(raised, 1.e-7);
    Require(repeated && repeated->Space().Degree() == 1, "repeated reduction");

    const auto broken = Basis::Adopt(2, {0., 0., 0., .5, .5, .5, 1., 1., 1.}).value();
    const auto cut    = Curve::Create(broken, std::span(net).first(6)).value();
    Require(!ReduceDegreeOnce(cut, 1.) && !ReduceDegree(cut, 1.), "discontinuous reduction");
}

/**
 * @brief Verifies join orientation, smooth and sharp joints, gaps and disconnected chains.
 */
void CheckSplineJoins() {
    const Point a(0.), b(1., 0., 0.), c(1., 1., 0.);
    const auto  first = Curve::Line(a, b).value(), second = Curve::Line(b, c).value();
    for (bool reverse : {false, true}) {
        for (bool flip : {false, true}) {
            const auto result = JoinCurves(
                reverse ? first.Reversed() : first, flip ? second.Reversed() : second, 1.e-7);
            Require(result && result->Controls().size() == 3, "missing corner join");
            const auto range = result->Space().Range();
            Require(
                result->Point(range.x + 1.) == b && result->Point(range.x) == (reverse ? c : a) &&
                    result->Point(range.y) == (reverse ? a : c),
                "corner join orientation");
            const auto corner = WithoutSmoothJoints(*result, .02);
            Require(corner && corner->curve_.Space() == result->Space(), "joint erased a corner");
        }
    }
    const auto near = Curve::Line(Point(1.000001, 0., 0.), 2. * b).value();
    Require(
        JoinCurves(first, near, 1.e-5).value().Controls().size() == 2 &&
            !JoinCurves(first, near, 1.e-8),
        "endpoint gap budget");
    std::array<BezierPolygon, 2> pieces{
        BezierPolygon{{0., 0.}, {1., 0.}, {2., 0.}, {3., 0.}},
        BezierPolygon{{3., 0.}, {5., 0.}, {7., 0.}, {9., 0.}}
    };
    const auto joined = JoinBezierPieces(pieces, 1.e-9);
    Require(
        joined && joined->curve_.Controls().size() == 4 &&
            glm::distance(joined->curve_.Point(1. / 3.).value(), 3. * b) < 1.e-12,
        "unequal speed Bezier join");
    std::ranges::reverse(pieces[1]);
    const std::array loose{
        pieces[1], BezierPolygon{{1., 8.}, {2., 9.}},
         pieces[0]
    };
    const auto chains = JoinBezierChains(loose, 1.e-9);
    Require(
        chains.size() == 2 && chains[0].pieces_.size() == 2 && chains[0].joined_ &&
            chains[1].joined_ && chains[1].pieces_.size() == 1 &&
            chains[1].pieces_.front().first == 1,
        "chain membership");
    Require(
        !JoinBezierPieces(pieces, .1) && !JoinBezierPieces({}, 0.) &&
            !WithoutSmoothJoints(first, -1.),
        "invalid joint accepted");
}

/**
 * @brief Checks normalized parameters, tangent signs, displacement budgets and malformed fit data.
 */
void CheckRebuild() {
    const auto         space = Basis::Adopt(3, {2., 2., 2., 2., 5., 5., 5., 5.}).value();
    const SpatialCubic points{Point(0.), Point(1., 2., 0.), Point(2., 2., 0.), Point(3., 0., 0.)};
    std::vector<glm::dvec4> poles;
    std::vector<glm::dvec2> planar;
    for (auto v : points) {
        poles.emplace_back(v, 1.);
        planar.emplace_back(v);
    }
    const auto source = Curve::Create(space, poles).value();
    const auto start = points[1] - points[0], end = points[3] - points[2];
    const auto fit = RebuildWithin(source, 3, 1.e-9, start, end, 4);
    Require(
        fit && fit->bound_ <= 1.e-9 && fit->curve_.Space().Range() == glm::dvec2(0., 1.),
        "rebuild on native domain");
    Require(
        !CurveDistance(source, fit->curve_) && !RebuildWithin(source, 3, 1.e-30) &&
            !RebuildWithin(source, 3, 1.e-7, -start) &&
            !RebuildWithin(source, 3, 1.e-7, Point(0.)) &&
            !RebuildWithin(source, 2, .1, start, end, 3) && !RebuildWithin(source, 2, 0.),
        "invalid rebuild constraints");
    const auto spline = UVSpline::Create(space.Knots(), planar).value();
    const auto lower  = DegreeReduced(spline).value();
    Require(
        lower.Space().Degree() == 2 && SplineDistanceBound(spline, lower).value() < 1.e-10,
        "reversible degree reduction");
    for (unsigned i = 0; i <= 256; ++i) {
        const double t = double(i) / 256.;
        const auto   v = source.Point(2. + 3. * t).value();
        Require(
            glm::distance(v, fit->curve_.Point(t).value()) <= fit->bound_ + 1.e-14,
            "rebuild bound after normalization");
        Require(
            glm::distance(glm::dvec2(v), lower.Point(2. + 3. * t).value()) < 1.e-12,
            "degree reduction moved quadratic");
    }
    std::array<SpatialCubic, 1> piece{points};
    const auto                  bounds = FitSplineBounds(piece).value();
    const std::array            bad{
        std::pair<std::size_t, Point>{2, Point(0.)}
    };
    Require(
        bounds.deviation_ == 0. && bounds.bulge_ >= 2. && bounds.bulge_ < 2. + 1.e-12 &&
            !FitSplineBounds(std::array{points, points}) && !FitSplineBounds(piece, bad),
        "chord or witness bound");
}

/**
 * @brief Compares every supported local degree against the global rational basis on clipped spans.
 */
void CheckSpanExtraction() {
    for (unsigned d = 1; d <= 16; ++d) {
        const auto              basis = Basis::Uniform(d, d + 9).value();
        const auto              knots = basis.Knots();
        std::vector<glm::dvec4> poles;
        for (unsigned i = 0; i < basis.Count(); ++i) {
            const double w = 1. + .3 * (i % 5);
            poles.emplace_back(std::sin(i) * w, std::cos(i) * w, double(i) * w, w);
        }
        const auto curve = Curve::Create(basis, poles).value();
        for (std::size_t i = d; i < basis.Count(); ++i) {
            const double a = std::lerp(knots[i], knots[i + 1], .11),
                         b = std::lerp(knots[i], knots[i + 1], .92);
            std::array<glm::dvec4, 17> net;
            std::copy_n(poles.begin() + (i - d), d + 1, net.begin());
            Require(Detail::BezierSpan(basis, i, a, b, net), "extract clipped span");
            const auto part =
                Curve::Create(*Basis::Uniform(d), std::span(net).first(d + 1)).value();
            for (unsigned j = 0; j <= 16; ++j) {
                const double u = double(j) / 16.;
                Require(
                    glm::distance(part.Point(u).value(), curve.Point(std::lerp(a, b, u)).value()) <
                        1.e-11,
                    "local Bezier polynomial differs from original spline");
            }
        }
    }
}

/**
 * @brief Verifies exact interior extrema and sampled enclosure on retraced rational splines.
 */
void CheckLinearExtents() {
    using UV = glm::dvec2;
    const std::array<UV, 3> poles{
        {{0., 0.}, {2., 0.}, {0., 0.}}
    };
    const auto basis = Basis::Uniform(2).value();
    for (double w : {.125, .5, 1., 3., 128.}) {
        const auto bound = LinearImage(poles, 2, basis.Knots(), std::array{1., w, 1.}, 0.).value();
        const auto ends  = std::get<PlanarLine>(bound);
        const auto maximum = 2. * w / (1. + w);
        Require(
            ends[0].x <= 0. && ends[0].x >= -3.e-10 && ends[1].x >= maximum &&
                ends[1].x <= maximum + 3.e-10,
            "rational interior maximum");
    }
    for (unsigned d = 1; d <= 9; ++d) {
        const auto          space = Basis::Uniform(d, 48).value();
        std::vector<UV>     points;
        std::vector<double> weights;
        for (unsigned i = 0; i < space.Count(); ++i) {
            points.emplace_back(std::sin(1.7 * i), 0.);
            weights.push_back(.5 + double(i % 5));
        }
        const auto result   = LinearImage(points, d, space.Knots(), weights, 0.).value();
        const auto ends     = std::get<PlanarLine>(result);
        const auto [lo, hi] = std::minmax(ends[0].x, ends[1].x);
        const auto curve =
            Curve::Create(space, HomogeneousControls(points, weights).value()).value();
        for (unsigned i = 0; i <= 4096; ++i) {
            const auto x = curve.Point(double(i) / 4096.).value().x;
            Require(lo <= x && x <= hi, "projected spline outside reported extent");
        }
    }
}

/**
 * @brief Exercises exact contacts, degeneracy, retracing, ray direction and projection rank.
 */
void CheckSections() {
    using UV = glm::dvec2;
    const Point                     z(0., 0., 1.);
    const PlaneForm                 plane{};
    const std::array<glm::dvec4, 4> cubic{
        {{0., 0., 1., 1.}, {1., 0., -1., 1.}, {2., 0., 1., 1.}, {3., 0., -1., 1.}}
    };
    const auto inflection = Curve::Create(*Basis::Uniform(3), cubic).value();
    const auto cut        = SectionByPlane(inflection, plane).value();
    Require(
        cut.points_.size() == 1 && cut.points_[0] == UV(1.5, 0.) && cut.parameters_[0] == .5,
        "triple root must not drift");
    Require(
        !SectionByPlane(inflection, plane, UV(.8, .2)) &&
            !SectionByPlane(inflection, PlaneForm{{}, z, z}),
        "invalid section");
    const auto line  = Curve::Line({0., 0., 0.}, {2., 0., 0.}).value();
    const auto above = Curve::Line({1., -2., 3.}, {1., 2., 3.}).value();
    Require(
        SectionByPlane(line, plane)->in_plane_ && Crossings(line, above).value().empty(),
        "disjoint segments in space");
    const auto projected = Crossings(line, above, z).value();
    Require(
        projected.size() == 1 && projected[0].parameters_ == UV(.5) &&
            projected[0].on_b_ - projected[0].on_a_ == 3. * z,
        "orthographic depth witnesses");
    const auto overlap = Crossings(line, Curve::Line({3., 0., 0.}, {1., 0., 0.}).value()).value();
    Require(overlap.size() == 1 && overlap.front().parameters_ == UV(.5, 1.), "reversed overlap");
    const std::array<glm::dvec4, 3> parabola{
        {{0., 1., 0., 1.}, {1., -1., 0., 1.}, {2., 1., 0., 1.}}
    };
    const auto arch  = Curve::Create(*Basis::Uniform(2), parabola).value();
    const auto touch = Crossings(arch, line, {}, 1.e-8).value();
    Require(
        touch.size() == 1 && glm::distance(touch[0].parameters_, UV(.5)) < 1.e-8,
        "isolated tangency");
    const std::array<glm::dvec4, 3> mirror{
        {{0., -.5, 0., 1.}, {1., 1.5, 0., 1.}, {2., -.5, 0., 1.}}
    };
    const auto cuts = Crossings(arch, Curve::Create(*Basis::Uniform(2), mirror).value()).value();
    Require(
        cuts.size() == 2 && glm::distance(cuts[0].parameters_, UV(.25)) < 1.e-9 &&
            glm::distance(cuts[1].parameters_, UV(.75)) < 1.e-9,
        "two nonlinear crossings");
    Require(
        !Crossings(line, arch, Point(0.)) && !Crossings(line, arch, {}, -1.), "invalid crossing");
    const auto rear = ClosestToRay(line, {1., 0., 3.}, z).value();
    Require(
        rear.curve_.distance_ == 3. && rear.curve_.parameter_ == .5 &&
            !ClosestToRay(line, Point(0.), Point(0.)),
        "forward half ray");
    const std::array<UV, 3> points{
        {{0., 0.}, {1., 0.}, {2., 0.}}
    };
    const auto nearest = BSplineClosest(points, 2, {.5, 1.}).value();
    Require(
        nearest.analytic_gradient_ && nearest.point_ == UV(.5, 0.) &&
            nearest.normal_ == UV(0., 1.) && nearest.signed_distance_ == 1.,
        "signed planar gradient");
    const PlaneForm side{
        {},
        {0., 1., 0.},
        z
    };
    const CircularArc circle{
        {0., 0.},
        2., 0., 2. * std::numbers::pi
    };
    const auto images = ProjectArcs(plane, side, std::span(&circle, 1)).value();
    Require(images.size() == 1 && std::holds_alternative<PlanarLine>(images[0]), "edge-on line");
    const auto ends     = std::get<PlanarLine>(images[0]);
    const auto [lo, hi] = std::minmax(ends[0].x, ends[1].x);
    Require(
        lo <= -2. && hi >= 2. && hi - lo <= 4. + 3.e-10 && ends[0].y == 0. && ends[1].y == 0.,
        "edge-on diameter with outward rounding");
    for (unsigned j = 1; j <= 100000; ++j) {
        const double                    a = double(j + 1) / 100003., w = 1. + double(j % 11);
        const std::array<glm::dvec4, 2> poles{
            {{0., 0., -a, 1.}, {w, 0., (1. - a) * w, w}}
        };
        const auto weighted = Curve::Create(*Basis::Uniform(1), poles).value();
        const auto hit      = SectionByPlane(weighted, plane).value();
        const auto pick     = ClosestToRay(weighted, {a, 0., -2.}, z).value();
        const auto expected = a / (a + (1. - a) * w);
        Require(
            hit.points_.size() == 1 && std::abs(hit.parameters_[0] - expected) < 1.e-12 &&
                std::abs(hit.points_[0].x - a) < 1.e-12 &&
                std::abs(pick.curve_.parameter_ - expected) < 1.e-12 &&
                pick.curve_.distance_ < 1.e-12,
            "weighted section and ray parameter");
    }
}

/**
 * @brief Checks arc length independently against analytic loci, singular inputs and shared
 * topology.
 * @param strict Require the analytic distance and frame thresholds even on known SMLib outliers.
 */
void CheckCurveMetrics(bool strict) {
    constexpr double kPi = std::numbers::pi;
    const Point      origin(1., 2., 3.), x(1., 0., 0.), y(0., 1., 0.), z(0., 0., 1.);
    const auto       circle  = Curve::Arc(origin, 4. * x, z, 2. * kPi).value();
    const auto       reverse = circle.Reversed();
    const auto       form    = CurveCircle(reverse);
    Require(
        form && glm::distance(form->center_, origin) < 1.e-12 &&
            glm::distance(form->axis_, -z) < 1.e-12,
        "reversed circle");
    std::uint64_t signature        = 14695981039346656037ULL;
    unsigned      distanceFailures = 0, frameFailures = 0;
    for (unsigned i = 0; i <= 256; ++i) {
        const double u = double(i) / 256., angle = 2. * kPi * u;
        const auto   radial = std::cos(angle) * x + std::sin(angle) * y;
        const auto   sample = PointAtArcLength(circle, 8. * kPi * u);
        const auto   back   = PointAtArcLength(reverse, 8. * kPi * u, true);
        Require(sample && back, "circle inversion");
        for (const auto* value : {&*sample, &*back}) {
            const auto& p = value->point_;
            for (double v : {value->parameter_, p.x, p.y, p.z}) {
                signature ^= std::bit_cast<std::uint64_t>(v);
                signature *= 1099511628211ULL;
            }
            Require(
                std::abs(glm::distance(p, origin) - 4.) < 1.e-12 &&
                    std::abs(p.z - origin.z) < 1.e-12,
                "circle locus");
        }
        if (!(glm::distance(sample->point_, origin + 4. * radial) < 1.e-9 &&
              glm::distance(sample->point_, back->point_) < 1.e-9)) {
            ++distanceFailures;
        }
        const auto frame    = TangentAndCurvature(circle, sample->parameter_);
        const auto measured = (sample->point_ - origin) * .25;
        Require(
            frame && glm::distance(frame->first, glm::cross(z, measured)) < 1.e-12 &&
                glm::distance(frame->second, -measured * .25) < 1.e-12,
            "circle curvature");
        if (!(glm::distance(frame->first, glm::cross(z, radial)) < 1.e-9 &&
              glm::distance(frame->second, -radial * .25) < 1.e-9)) {
            ++frameFailures;
        }
    }
    std::cout << "Circle distance and frame outside analytic thresholds: " << distanceFailures
              << " and " << frameFailures << "/257\n";
    Require(signature == 0xb9c20e6870c4b4e9ULL, "SMLib circle parameter and position bits");
    Require(!strict || (!distanceFailures && !frameFailures), "analytic circle distance and frame");
    const auto tilted = ArcThrough(x, z, -x);
    Require(
        tilted && std::abs(ArcLength(*tilted).value() - kPi) < 1.e-11 &&
            glm::distance(LengthAndMidpoint(*tilted)->second, z) < 1.e-11,
        "tilted arc");
    Require(
        !ArcThrough(x, x, y) && !ArcThrough(x, 2. * x, 3. * x) &&
            !ArcCurve(origin, z, -1., origin + x, kPi) && !EllipseLengthInPlane(x, x, z, 2.),
        "invalid arc");
    Require(
        !ArcLength(circle, glm::dvec2(.7, .4)) && !PointAtArcLength(circle, -1.) &&
            !LengthAndMidpoint(circle, glm::dvec2(.4, .4)) &&
            !ArcLength(circle, glm::dvec2(0., 2.)),
        "curve limits");
    const auto h        = std::array{glm::dvec4(0., 0., 0., 1.), glm::dvec4(12., 0., 0., 3.)};
    const auto weighted = Curve::Create(*Basis::Uniform(1), h).value();
    const auto half     = PointAtArcLength(weighted, 2.);
    Require(
        half && std::abs(half->parameter_ - .25) < 1.e-12 && std::abs(half->point_.x - 2.) < 1.e-12,
        "projective segment");
    const auto end  = FindParameterAtArcLength(weighted, 0., 4. + 1.e-9);
    const auto past = FindParameterAtArcLength(weighted, 1., -5.);
    Require(
        end && end->first == 1. && !end->second && past && past->first == 0. && past->second,
        "signed arc end tolerance");
    Require(
        !FindParameterAtArcLength(weighted, -1., 1.) &&
            !FindParameterAtArcLength(weighted, 0., std::numeric_limits<double>::infinity()) &&
            !ArcLength(weighted, {}, 0.) &&
            !ArcLength(weighted, {}, std::numeric_limits<double>::quiet_NaN()),
        "invalid arc inputs");
    const auto                   line = Curve::Line(origin, origin + x).value();
    const auto                   next = Curve::Line(origin + x, origin + x + y).value();
    std::array<CurveInterval, 2> chain{
        {{line, {0., 1.}}, {next, {0., 1.}}}
    };
    const auto join = PointAlongCurves(chain, .5);
    Require(join && join->direction_ == x && join->origin_ == origin + x, "incoming tangent");
    chain[1].second.x = .1;
    Require(!PointAlongCurves(chain, 0.) && !PointAlongCurves({}, .5), "whole chain validation");
    const auto  block = Box(Point(2.));
    const auto& shell = block.Shell();
    for (std::size_t i = 0; i < shell.edges_.size(); ++i) {
        const auto datum = PointAlongEdge(shell, i, .25);
        Require(
            datum && datum->origin_ == shell.EdgePoint(i, .25) && EdgeLine(shell, i) &&
                !EdgeCircle(shell, i),
            "solid straight edge");
    }
    Require(
        !PointAlongEdge(shell, shell.edges_.size(), .2) && !EdgeLine(shell, shell.edges_.size()) &&
            !PointAlongEdge(shell, 0, 1.2),
        "invalid edge");
    const auto body  = Cylinder(2., 5.);
    unsigned   rings = 0;
    for (std::size_t i = 0; i < body.Shell().edges_.size(); ++i) {
        if (const auto support = EdgeCircle(body.Shell(), i)) {
            const auto datum = PointAlongEdge(body.Shell(), i, .31);
            Require(
                datum && !EdgeLine(body.Shell(), i) &&
                    std::abs(glm::distance(datum->origin_, support->center_) - 2.) < 1.e-9,
                "solid curved edge");
            ++rings;
        }
    }
    Require(rings >= 2 && body.Shell().IsClosedManifold(), "cylinder datums");
}

/**
 * @brief Validates cyclic C2 joins, natural end conditions and malformed fitting metadata.
 */
void CheckPlanarFit() {
    using UV = glm::dvec2;
    const std::array points{UV(0., 0.), UV(1., 4.), UV(5., 1.), UV(9., 2.), UV(0., 0.)};
    Require(
        CheckPeriodic(points) && !CheckPeriodic(std::span(points).first(4)) &&
            !FitSplines(points, true, 3),
        "fit validation");
    const auto pieces  = FitBeziers(points, true).value();
    const auto limited = FitSplines(points, true, 4).value();
    Require(limited.size() == pieces.size(), "fit control limit");
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const auto j     = (i + 1) % pieces.size();
        const auto first = limited[i].Space().Range(), second = limited[j].Space().Range();
        const auto a = limited[i].Derivatives(first.y, 2).value(),
                   b = limited[j].Derivatives(second.x, 2).value();
        for (unsigned k = 0; k <= 2; ++k) {
            Require(glm::distance(a[k], b[k]) < 1.e-10, "cyclic C2 seam");
        }
        Require(glm::distance(a[0], points[i + 1]) < 1.e-12, "interpolation sample");
    }
    const auto open  = FitSplines(points).value();
    const auto range = open.front().Space().Range();
    for (double t : {range.x, range.y}) {
        const auto jet = open.front().Derivatives(t, 2).value();
        Require(glm::length(jet[2]) < 1.e-10, "natural end curvature");
    }
    const std::array knots{0., 0., .5, 1., 1.};
    const std::array weights{1., 0., 2.};
    Require(
        !CheckControl(3, 1, knots, weights) && !CheckControl(3, 1, knots, {}, 2) &&
            !CheckControl(3, 1, std::array{0., 0., 0., 1., 1.}, {}) &&
            !HomogeneousControls(std::span(points).first(3), weights),
        "invalid weights or knots");
    const auto rational =
        UVSpline::Rational(
            std::array{0., 0., 1., 1.}, std::array{Point(0., 0., 1.), Point(2., 0., 2.)})
            .value();
    const auto jet = rational.Derivatives(.5, 4).value();
    Require(
        std::abs(jet[4].x + 48. / std::pow(1.5, 5)) < 1.e-12 && !rational.Derivatives(.1, 5),
        "rational derivative recurrence");
}

/**
 * @brief Tests datum tolerances, extreme coordinates and degeneracy without a reference process.
 */
void CheckDatums() {
    const Point a{1., 2., 3.}, b{4., 6., 3.}, c{1., 2., 4.};
    const auto  plane = PlaneThroughPoints(a, b, c);
    const auto  line  = LineThroughPoints(a, b);
    Require(line && plane && glm::distance(line->direction_, plane->du_) < 1.e-12, "datum axes");
    Require(
        !LineThroughPoints(a, a) && !PlaneThroughPoints(a, b, b) &&
            !Centroid(std::array{
                a
    }) &&
            !LinesClosest(*line, *line) && !LineMeetsPlane(*line, *plane) &&
            !PlaneThroughLines({a, {1., 0., 0.}}, {c, {0., 1., 0.}}),
        "degenerate datum");
    const auto d    = PointDistance(a, b);
    const auto top  = std::numeric_limits<double>::max();
    const auto unit = UnitDirection({top, top, 0.});
    Require(
        d && d->value_ == 5. && d->bound_ >= 0. && PointsMeet(a, b, 5.) == true && unit &&
            std::abs(glm::length(*unit) - 1.) < 1.e-14 && !PointDistance(Point(top), Point(-top)),
        "measurement range");
    const auto inf    = std::numeric_limits<double>::infinity();
    const auto bounds = PointBoundsCenter(std::array{a, Point(inf), b});
    Require(
        bounds && *bounds == (a + b) * .5 && !PointBoundsCenter({}) && !UnitDirection(Point(inf)),
        "finite bounds");
    const std::array path{
        Point{1., 0., 0.},
        Point{0., 1., 0.},
        Point{1., 0., 0.}
    };
    const auto frame   = PlaneAlongPath(a, path[0], {}, path);
    const auto flipped = PlaneAlongPath(a, path[0], std::array{path[1]}, path);
    Require(frame && flipped && glm::dot(frame->dv_, flipped->dv_) < -.999, "path wall sense");

    /*
     * Datum queries operate on untrimmed supports. The cylinder foot lies
     * above the chart, and the decreasing cone points back from its apex.
     */
    const auto cylinder = Surface::CylinderPatch({}, 2., {0., 2.}, {0., 3.});
    const auto foot     = SurfaceFootAndNormal(cylinder, {0., 5., 7.});
    const auto cone     = Surface::FrustumPatch({}, 2., 1., 4., {0., 2.});
    const auto axis     = SurfaceAxis(cone);
    Require(
        foot && foot->origin_ == Point(0., 2., 7.) && foot->direction_ == Point(0., 1., 0.) &&
            axis && axis->origin_ == Point(0., 0., 8.0000000000000018) &&
            axis->direction_ == Point(0., 0., -1.) && !SurfaceFootAndNormal(cone, {1., 0., 10.}) &&
            !FacingPoint(cone, {1., 0., 9.}, {1., 0., 0.}, 0.),
        "untrimmed support");
    const auto sphere = Sphere(3.);
    const auto torus  = Torus(5., 2.);
    Require(
        !SurfaceFootAndNormal(torus, {5., 0., 0.}) && !SurfaceFootAndNormal(sphere, {}) &&
            !SurfaceAxis(sphere) && !SurfaceCentre(cone) &&
            !FacingPoint(torus, a, {0., 0., 1.}, .5) && !SurfaceAxis({}) &&
            !SurfaceFootAndNormal({}, a),
        "ambiguous surface datum");
}

/**
 * @brief Checks signed section areas and volumes in tilted frames including narrow orbits.
 */
void CheckToolFrames() {
    constexpr auto pi = std::numbers::pi;
    for (unsigned i = 0; i < 2048; ++i) {
        const double x = 4. + (i % 17) * .5, a = x + 1. + (i % 23) * .25, h = 1. + (i % 10),
                     b   = .5 + (i % 7) * .25;
        const auto alpha = std::atan(b / a);
        const auto t     = i % 2 == 0 ? alpha * .5 : .5 + i % 37 * .054;
        /*
         * The residual notch is the outer sector less two corner triangles.
         * It disappears where the endpoint traces first meet.
         */
        const auto dent   = t < 2. * alpha
                                ? (a * a + b * b) * (alpha - .5 * t) - a * (b - a * std::tan(.5 * t))
                                : 0.;
        const auto target = (2. * (a - x) * b + .5 * (a * a + b * b - x * x) * t +
                             (a * a + b * b) * alpha - a * b - dent) *
                            h;
        const auto inspect = [](const Body& body, double expected) {
            Require(
                body && body.Check() && body.Shell().IsClosedManifold() &&
                    std::abs(body.Volume() / expected - 1.) < 1.e-9,
                "inclined tool envelope");
        };
        const auto square = Box({a - x, 2 * b, h}, {x, -b, 0.});
        inspect(SweptVolume(square, SolidMotion::Turn({}, t)), target);

        const auto   n = glm::normalize(Point{x, b, a});
        const auto   u = glm::normalize(glm::cross(n, Point{0., 1., 0.}));
        const auto   v = glm::cross(n, u);
        const Point  o{2., -5., 6.};
        const Region r{
            {{x, -b}, {a, -b}, {a, b}, {x, b}},
            {},
            {o, u, v}
        };
        const auto tilted = Extrude(r, h);
        const auto path   = SolidMotion::Turn({o, n}, t);
        inspect(SweptVolume(tilted, path), target);
        const auto mill = Cylinder(b, h, {o + x * u, u, v});
        inspect(SweptVolume(mill, path), (pi * b * b + 2 * b * x * t) * h);
        inspect(
            SweptVolume(mill, SolidMotion::Slide(a * u + b * v - x * n)),
            pi * b * b * (h + x) + 2. * b * h * std::hypot(a, b));
        inspect(
            SweptVolume(tilted, SolidMotion::Slide(x * u + b * v + a * n)),
            2 * b * (a - x) * (h + a) + 2 * b * h * x + (a - x) * h * b);
    }
}

/**
 * @brief Checks moving silhouettes, characteristic arcs, hollow tools and signed leads.
 */
void CheckSolidMotion() {
    using M                = SolidMotion;
    constexpr auto pi      = std::numbers::pi;
    const auto     box     = Box({10., 6., 4.});
    const auto     shifted = SweptVolume(box, M::Slide({8., 5., 3.}));
    CheckSweep(shifted, 812.);
    Require(
        shifted.Counts().faces_ == 12 && std::abs(shifted.Area() - 542.6189318971692) < 1.e-10,
        "box silhouette");
    CheckSweep(SweptVolume(box, M::Slide({8., 5., 0.})), 632.);
    Region bar;
    bar.outer_ = {
        {4.,  0.},
        {6., -2.},
        {8.,  0.},
        {6.,  2.}
    };
    const auto turned = SweptVolume(Extrude(bar, 3.), M::Turn({}, pi / 2.));
    CheckSweep(turned, 3. * (8. + 12. * pi));
    Require(std::abs(turned.Area() - 181.8880169477256) < 1.e-9, "diamond turn");
    const auto square = Box({2., 2., 3.}, {4., -1., 0.});
    for (double t : {.1, .5 * pi}) {
        const auto half = std::atan(1. / 6.);
        const auto dent =
            t < 2. * half ? 37. * (half - .5 * t) - 6. * (1. - 6. * std::tan(.5 * t)) : 0.;
        const auto volume = 3. * (4. + 10.5 * t + 37. * half - 6. - dent);
        CheckSweep(SweptVolume(square, M::Turn({}, t)), volume);
        CheckSweep(
            SweptVolume(
                square,
                M::Turn(
                    {
                        {},
                        {0., 0., -1.}
        },
                    t)),
            volume);
    }
    const auto mill = Cylinder(
        2.,
        5.,
        {
            {10., 0., 0.}
    });
    CheckSweep(SweptVolume(mill, M::Turn({}, pi / 2.)), 120. * pi);
    CheckSweep(SweptVolume(mill, M::Slide({3., 4., -2.})), 28. * pi + 100.);
    CheckSweep(SweptVolume(mill, M::Slide({3., 4., 0.})), 20. * pi + 100.);
    const auto tube = Tube(2., 1., 5.);
    CheckSweep(
        SweptVolume(tube, M::Slide({1., 0., 0.})),
        5. * (4. * pi + 4. - 2. * pi / 3. + std::sqrt(.75)),
        1);
    CheckSweep(
        SweptVolume(
            tube,
            M::Screw(
                {
                    {0., 0.,  4.},
                    {0., 0., -3.}
    },
                8. * pi,
                2.)),
        21. * pi,
        1);
    CheckSweep(SweptVolume(Frustum(2., 1., 5.), M::Slide({0., 0., -2.})), (35. / 3. + 8.) * pi);
    Region plate;
    plate.outer_ = {
        { 0.,  0.},
        {10.,  0.},
        {10., 10.},
        { 0., 10.}
    };
    plate.holes_ = {
        {{3., 3.}, {7., 3.}, {7., 7.}, {3., 7.}}
    };
    const auto pierced = Extrude(plate, 3.);
    CheckSweep(SweptVolume(pierced, M::Slide({1., 1., 0.})), 333., 1);
    CheckSweep(SweptVolume(pierced, M::Slide({8., 5., 0.})), 690.);
    Require(
        !SweptVolume({}, M::Slide({1., 0., 0.})) && !SweptVolume(box, M::Slide({})) &&
            !SweptVolume(box, M::Turn({}, 2. * pi)) &&
            !SweptVolume(tube, M::Screw({}, 201. * pi, 1.)) &&
            !SweptVolume(tube, M::Turn({{}, {}}, 1.)) && !SweptVolume(mill, M::Screw({}, 1., 1.)) &&
            !SweptVolume(tube, M::Slide({0., 0., std::numeric_limits<double>::infinity()})),
        "motion refusal");
    BodyHistory history;
    Require(
        history.Commit(box) && history.Commit(shifted) && history.Undo() &&
            &history.Current().Shell() == &box.Shell() &&
            !history.Commit(SweptVolume(box, M::Slide({}))) && history.Redo() &&
            &history.Current().Shell() == &shifted.Shell(),
        "tool rollback");
}

/**
 * @brief Verifies straight, inclined and drafted profiles against exact section integrals.
 */
void CheckExtrusions() {
    constexpr auto pi = std::numbers::pi;
    const Point    z{0., 0., 1.};
    const auto     arc = [&](Point center, Point radial, double angle) {
        return Curve::Arc(center, radial, z, angle).value();
    };
    const auto       line = [](Point a, Point b) { return Curve::Line(a, b).value(); };
    const auto       disc = arc({}, {3., 0., 0.}, 2. * pi);
    const auto       bore = arc({}, {2.5, 0., 0.}, 2. * pi);
    const std::array tube{disc, bore};
    const auto       round = Extrude(tube, -3. * z);
    Require(round && round.ExactCylinderFace(2) && round.ExactCylinderFace(4), "analytic tube");
    CheckSweep(round, 3. * pi * 2.75, 1);
    CheckSweep(Extrude(tube, {1., 2., 3.}), 3. * pi * 2.75, 1);
    const auto shifted = arc({}, {0., -2.5, 0.}, 2. * pi).Reversed();
    CheckSweep(Extrude(std::array{disc, shifted}, z, 3.), 3. * pi * 2.75, 1);
    const auto inner  = 2.95 / std::numbers::sqrt2;
    const auto narrow = arc({}, {inner, inner, 0.}, 2. * pi);
    CheckSweep(Extrude(std::array{disc, narrow}, {1., 2., 3.}), 3. * pi * (9. - 2.95 * 2.95), 1);
    const auto cone = Extrude(std::array{disc}, -5. * z, 2., std::atan(.5));
    CheckSweep(cone, 2. * pi * 19. / 3.);
    const auto half     = arc({}, {2., 0., 0.}, pi);
    const auto diameter = line({-2., 0., 0.}, {2., 0., 0.});
    CheckSweep(Extrude(std::array{half, diameter}, {1., 2., 3.}), 6. * pi);
    const auto arch = Curve::Create(
                          Basis::Uniform(2).value(),
                          std::array<glm::dvec4, 3>{
                              {{3., 0., 0., 1.}, {3., 3., 0., 1.}, {0., 3., 0., 1.}}
    })
                          .value();
    const std::array contour{
        line({}, {3., 0., 0.}), arch.Insert(.37).value(), line({0., 3., 0.}, {})};
    CheckSweep(Extrude(contour, {.25, -1., -3.}), 22.5);

    /*
     * Four tangent quarters at fixed centers. The circular radii shrink with
     * height. Integrate the exact area polynomial through the middle slice.
     */
    std::vector<Curve> corners;
    for (const auto u : std::array<Point, 4>{
             {{1., 0., 0.}, {0., 1., 0.}, {-1., 0., 0.}, {0., -1., 0.}}
    }) {
        const auto v      = glm::cross(z, u);
        const auto center = 3. * (u + v);
        corners.push_back(arc(center, u, pi / 2.));
        corners.push_back(line(center + v, center + v - 6. * u));
    }
    const auto area    = [&](double r) { return 36. + 24. * r + pi * r * r; };
    const auto drafted = Extrude(corners, z, 3., std::atan(1. / 6.));
    CheckSweep(drafted, .5 * (area(1.) + 4. * area(.75) + area(.5)));
    Require(
        drafted.Counts().faces_ == 10 && drafted.Counts().edges_ == 24 &&
            drafted.Counts().vertices_ == 16,
        "rounded draft incidence");

    Region plate{
        {{0., 0.}, {8., 0.}, {8., 8.}, {0., 8.}},
        {{{3., 3.}, {5., 3.}, {5., 5.}, {3., 5.}}},
        {}
    };
    for (double h : {4., -4.}) {
        const Point move{1., -.5, h};
        CheckSweep(Extrude(plate, move), 240., 1);
        const auto withFoot = TaperedExtrude(plate, h, std::atan(.1), 2.);
        CheckSweep(withFoot, 232., 1);
        Require(withFoot.Counts().faces_ == 18, "straight base");
    }
    Require(
        !Extrude(plate, Point{0., 1., 0.}) && !TaperedExtrude(plate, 1., .1, 1.) &&
            !TaperedExtrude(plate, 2., std::atan(1.)) && !TaperedExtrude(plate, 2., -std::atan(.6)),
        "collapsed or crossing offsets");
    const auto lifted    = arc({0., 0., .01}, {1., 0., 0.}, 2. * pi);
    const auto displaced = arc({2.75, 0., 0.}, {.5, 0., 0.}, 2. * pi);
    const auto tangent   = arc({2.5, 0., 0.}, {.5, 0., 0.}, 2. * pi);
    Require(
        !Extrude(std::array{disc, lifted}, z) && !Extrude(std::array{disc, displaced}, z) &&
            !Extrude(std::array{disc, tangent}, z) && !Extrude(std::array{disc, disc}, z) &&
            !Extrude(std::array{half}, z) && !Extrude(tube, Point{}) && !Extrude(tube, z, 0.) &&
            !Extrude(tube, z, std::numeric_limits<double>::infinity()) &&
            !Extrude(tube, z, 1., pi * .5) && !Extrude(tube, Point{1., 0., 1.}, 1., .01) &&
            !Extrude(tube, z, 3., std::atan(.2)) && !Extrude(corners, z, 3., std::atan(.5)),
        "profile refusal");

    BodyHistory history;
    Require(
        history.Commit(round) && history.Commit(drafted) && history.Undo() &&
            &history.Current().Shell() == &round.Shell() &&
            !history.Commit(Extrude(std::array{half}, z)) && history.Redo() &&
            &history.Current().Shell() == &drafted.Shell() && contour[1].Controls().size() == 4,
        "extrusion rollback");
}

/**
 * @brief Exercises native skin interpolation, common poles and the wedge with a shared edge.
 * @details Includes SolidCore sweep regressions for square and round frustums,
 * eccentric domes and lofts with an explicit station before the apex.
 */
void CheckLofts() {
    constexpr auto pi = std::numbers::pi;
    const Point    z{0., 0., 1.};
    const auto     square = [](double x, double y, double size, double height) {
        Region r;
        r.outer_ = {
            {       x,        y},
            {x + size,        y},
            {x + size, y + size},
            {       x, y + size}
        };
        r.frame_.origin_.z = height;
        return r;
    };
    const auto polygon = [](const Region& r) {
        std::vector<Curve> edges;
        const auto         at = [&](std::size_t i) {
            const auto p = r.outer_[i % r.outer_.size()];
            return r.frame_.origin_ + p.x * r.frame_.du_ + p.y * r.frame_.dv_;
        };
        for (std::size_t i = 0; i < r.outer_.size(); ++i) {
            edges.push_back(Curve::Line(at(i), at(i + 1)).value());
        }
        return edges;
    };
    const auto disc = [&](double radius, double height, double turn = 0.) {
        return std::vector<Curve>{
            Curve::Arc(height * z, radius * Point(std::cos(turn), std::sin(turn), 0.), z, 2. * pi)
                .value()};
    };
    const auto a = square(0., 0., 20., 0.), b = square(5., 5., 10., 10.);
    auto       holeA = a, holeB = b;
    holeA.holes_    = {square(7., 7., 6., 0.).outer_};
    holeB.holes_    = {square(8., 8., 4., 0.).outer_};
    const auto duct = Loft(std::array{holeA, holeB});
    CheckSweep(Loft(std::array{a, b}, 1), 7000. / 3.);
    CheckSweep(duct, (700. - 76.) * 10. / 3., 1);
    const auto first = disc(5., 0.), last = disc(3., 10., .5);
    CheckSweep(Loft(std::array{first, last}), 490. * pi / 3.);
    CheckSweep(Loft(std::array{first, last}, 1, false), (34. + 15. * std::cos(.5)) * 10. * pi / 3.);

    auto side   = b;
    side.outer_ = {
        {0., 0.},
        {4., 0.},
        {4., 3.},
        {0., 3.}
    };
    auto raised       = side;
    raised.frame_.dv_ = z;
    const auto wedge  = Loft(std::array{side, raised});
    Require(
        wedge && wedge.Counts().faces_ == 5 && wedge.Counts().vertices_ == 6, "shared cap edge");
    CheckSweep(wedge, 18.);

    const auto  base = square(0., 0., 10., 0.);
    const Point apex{5., 5., 6.};
    const auto  pyramid = LoftToPoint(base, apex);
    CheckSweep(pyramid, 200.);
    for (const auto top : {
             apex, Point{ 8., 3.,  6.},
              Point{14., 5., -6.}
    }) {
        CheckSweep(LoftToPoint(base, top, true), 400.);
    }
    const auto half = std::array{
        Curve::Arc({}, Point(5., 0., 0.), z, pi).value(),
        Curve::Line({-5., 0., 0.}, {5., 0., 0.}).value()};
    CheckSweep(LoftToPoint(half, 5. * z, true), 125. * pi / 3.);
    CheckSweep(LoftToPoint(first, 5. * z, true), 250. * pi / 3.);
    CheckSweep(LoftToPoint(first, 10. * z), 250. * pi / 3.);

    /*
     * A nearly vertical cone tangent cancels the Z component of the
     * oriented area vector at some integration nodes.
     */
    const Point  center{-.3167471260033734, 2.962137797415805, .8757815683913418};
    const Point  tip{1.1176637305042192, -5.980690232199775, -4.116271898964501};
    const Point  axis{.13870064739734217, -.8647285620040295, -.4827076179904367};
    const Point  radial{-.07644812534920255, .47661549345000737, -.8757815683913418};
    const double radius = 3.5323038436955185;
    const auto   rim    = Curve::Arc(center, radial * radius, axis, 2. * pi).value();
    CheckSweep(
        LoftToPoint(std::array{rim}, tip), pi * radius * radius * glm::distance(center, tip) / 3.);

    const auto       bottom   = polygon(base);
    const auto       halfSize = polygon(square(2.5, 2.5, 5., 3.));
    const auto       bulge    = polygon(square(0., 0., 10., 3.));
    const std::array params{0., .5, 1.};
    CheckSweep(LoftToPoint(std::array{bottom, halfSize}, apex, params), 200.);
    CheckSweep(LoftToPoint(std::array{bottom, bulge}, apex, params), 480.);

    /*
     * A translated profile has a straight centerline even with uneven
     * section spacing. Evaluate the original sections between all knot spans.
     */
    const std::array    levels{0., .2, 1.3, 2.7, 3.5, 4.};
    std::vector<Curve>  rails;
    std::vector<Region> regions;
    for (double level : levels) {
        rails.push_back(Curve::Line({0., 0., level}, {2., 0., level}).value());
        regions.push_back(square(-1., -1., 2., level));
    }
    for (unsigned degree : {1u, 2u, 3u}) {
        const auto skin = LoftSurface(rails, degree);
        Require(bool(skin), "interpolating skin");
        for (const auto level : levels) {
            const auto p = skin.Point(.25, level / 4.);
            Require(p && glm::distance(*p, Point(.5, 0., level)) < 1.e-12, "skin interpolation");
        }
        CheckSweep(Loft(regions, degree), 16.);
    }

    /*
     * Both cubic interpolants stay away from the axis even though one
     * control row crosses it. An exact knot insertion recovers tight bounds.
     */
    const std::array waist{
        square(-2., -2., 4., 0.),
        square(-2.2, -2.2, 4.4, 1.5),
        square(-1., -1., 2., 3.),
        square(-2., -2., 4., 4.)};
    const std::array roundWaist{disc(2., 0.), disc(2.2, 1.5), disc(1., 3.), disc(2., 4.)};
    CheckSweep(Loft(waist), 53.46895298178033);
    CheckSweep(Loft(roundWaist), 42.29788530665312);

    auto crossed = halfSize;
    std::rotate(crossed.begin(), crossed.begin() + 2, crossed.end());
    const std::array pair{bottom, halfSize};
    Require(
        !Loft(std::array{bottom, crossed}) && !Loft(std::array{holeA, b}) && !Loft(pair, 0) &&
            !Loft(pair, 4) && !LoftToPoint(holeA, apex) && !LoftToPoint(base, {2., 2., 0.}, true) &&
            !LoftToPoint(pair, apex, std::array{0., 0., 1.}) &&
            !LoftToPoint(pair, apex, std::array{0., .5}) &&
            !LoftToPoint(
                pair, apex, std::array{0., std::numeric_limits<double>::quiet_NaN(), 1.}) &&
            !LoftSurface(std::array{rails[0], rim}) && !LoftSurface(rails, 4),
        "invalid loft accepted");
    BodyHistory history;
    Require(
        history.Commit(duct) && history.Commit(pyramid) && history.Undo() &&
            &history.Current().Shell() == &duct.Shell() &&
            !history.Commit(Loft(std::array{bottom, crossed})) && history.Redo() &&
            &history.Current().Shell() == &pyramid.Shell() && base.outer_[0] == glm::dvec2(0.),
        "loft rollback or input mutation");
}

/**
 * @brief Checks swept volumes by path length, including hollow and cyclic sections.
 * @details The sections have their centroid on the centerline. The first
 * moment along the inward bend direction therefore cancels exactly.
 */
void CheckPaths() {
    constexpr auto pi = std::numbers::pi;
    const Point    z{0., 0., 1.};
    const auto     line = [](Point a, Point b) { return Curve::Line(a, b).value(); };
    const auto     arc  = [&](Point center, Point radial, double angle) {
        return Curve::Arc(center, radial, z, angle).value();
    };
    const auto rim = [](double r) {
        return Curve::Arc({}, Point(0., r, 0.), Point(1., 0., 0.), 2. * std::numbers::pi).value();
    };
    const auto       inlet  = line({}, {4., 0., 0.});
    const auto       turn   = arc({4., 5., 0.}, {0., -5., 0.}, pi / 2.);
    const auto       outlet = line({9., 5., 0.}, {9., 8., 0.});
    const std::array path{inlet, turn, outlet};
    const std::array disk{rim(1.)};
    const std::array hollow{disk[0], rim(.4)};
    Region           square;
    square.frame_ = {
        {},
        {0., 1., 0.},
        z
    };
    square.outer_ = {
        {-1., -1.},
        { 1., -1.},
        { 1.,  1.},
        {-1.,  1.}
    };
    const double length = 7. + 2.5 * pi;
    const auto   bend   = Sweep(disk, path);
    CheckSweep(bend, pi * length);
    CheckSweep(Sweep(square, path), 4. * length);
    CheckSweep(Sweep(disk, std::array{arc({0., 5., 0.}, {0., -5., 0.}, pi / 2.)}), 2.5 * pi * pi);
    CheckSweep(Sweep(hollow, std::array{inlet}), .84 * 4. * pi, 1);

    const std::array loop{
        inlet,
        arc({4., 5., 0.}, {0., -5., 0.}, pi),
        line({4., 10., 0.}, {0., 10., 0.}),
        arc({0., 5., 0.}, {0., 5., 0.}, pi)};
    const auto closed = Sweep(square, loop);
    CheckSweep(closed, 4. * (8. + 10. * pi), 1);
    CheckSweep(Sweep(disk, loop), pi * (8. + 10. * pi), 1);
    const std::array offsets{
        inlet, line({4., 0., 0.}, {8., 1., 0.}), line({8., 1., 0.}, {12., 0., 0.})};
    CheckSweep(Sweep(square, offsets, SweepFrame::TRANSLATE), 48.);
    const auto sheet = SweepSurface(disk[0], turn);
    for (const auto u : {0., .19, .5, .8, 1.}) {
        for (const auto v : {0., .2, .55, 1.}) {
            const auto p = sheet.Point(u, v);
            const auto expected =
                disk[0].Point(u).value() + turn.Point(v).value() - turn.Point(0.).value();
            Require(p && glm::distance(*p, expected) < 1.e-12, "translation surface");
        }
    }

    glm::dmat4 identity(1.), mid(1.), end(1.);
    mid[3].x = 2.;
    mid[1].y = mid[2].z = 1.25;
    end[3].x            = 4.;
    CheckSweep(
        SweepStations(disk, std::array{identity, mid, end}), 4. * pi * (1. + 1. / 3. + 1. / 30.));
    mid[1].y = 0.;
    Require(!SweepStations(disk, std::array{identity, mid, end}), "singular station");
    mid                 = identity;
    mid[0].w            = .1;
    const auto tooTight = arc({0., .75, 0.}, {0., -.75, 0.}, pi / 2.);
    Require(
        !SweepStations(disk, std::array{identity, mid, end}) &&
            !Sweep(disk, std::array{tooTight}) && !Sweep(disk, std::array{inlet, outlet}) &&
            !Sweep(square, offsets) && !Sweep(disk, std::array{inlet, inlet.Reversed()}) &&
            !Sweep(square, std::array{inlet, inlet.Reversed()}, SweepFrame::TRANSLATE),
        "sweep contact, gap, projective map or cusp");
    BodyHistory history;
    Require(
        history.Commit(bend) && history.Commit(closed) && history.Undo() &&
            !history.Commit(Sweep(disk, std::array{tooTight})) &&
            &history.Current().Shell() == &bend.Shell() && history.Redo() &&
            &history.Current().Shell() == &closed.Shell(),
        "sweep rollback");
}

/**
 * @brief Tests native spline extrema, bounded projections and chart seam filtering.
 */
void CheckEdgePicks() {
    const auto shaft = Cylinder(5., 12.);
    const auto hit   = NearestEdge(shaft, {5., 0., 5.});
    const auto end   = NearestEdge(Box(Point(4.)), {-2., 0., 0.});
    Require(
        hit && hit->distance_ == 5. && end && end->distance_ == 2. &&
            !ClosestEdgePoint(shaft, 99, {}) && !NearestEdge({}, {}),
        "physical edge selection");
    const auto circle = Curve::Arc({}, {5., 0., 0.}, {0., 0., 1.}, 2. * std::numbers::pi);
    Require(bool(circle), "circle fixture");
    for (unsigned i = 0; i < 1024; ++i) {
        const double angle = .123 * i;
        const Point  radial{std::cos(angle), std::sin(angle), 0.};
        const auto   query = 7. * radial + Point{0., 0., 11.};
        const auto   full  = ClosestPoint(*circle, query);
        const auto   pick  = NearestEdge(shaft, query);
        Require(
            full && pick && std::abs(pick->distance_ - std::sqrt(5.)) < 1.e-10 &&
                glm::distance(full->point_, 5. * radial) < 1.e-10 &&
                glm::distance(pick->point_, 5. * radial + Point{0., 0., 12.}) < 1.e-10 &&
                glm::distance(
                    *shaft.Shell().EdgePoint(pick->edge_, pick->fraction_), pick->point_) < 1.e-10,
            "circular pick or parameter");
    }

    /*
     * The middle of this parabola is a stationary maximum of distance.
     * Both equal minima lie away from knots and endpoints.
     */
    const auto parabola = Curve::Create(
        *Basis::Uniform(2),
        std::array{
            glm::dvec4{-1.,  1., 0., 1.},
            glm::dvec4{ 0., -1., 0., 1.},
            glm::dvec4{ 1.,  1., 0., 1.}
    });
    const auto closest = ClosestPoint(*parabola, {0., 1., 0.});
    Require(
        closest && std::abs(closest->distance_ - std::sqrt(.75)) < 1.e-12 &&
            std::abs(closest->point_.y - .5) < 1.e-12,
        "nonlocal stationary point");
    const auto maximum = LocalCurvePoint(*parabola, {0., 1., 0.}, .5, CurveExtremumMode::Maximum);
    const auto normal  = LocalCurvePoint(*parabola, {0., 1., 0.}, .5, CurveExtremumMode::Normal);
    Require(
        maximum && normal && maximum->parameter_ == .5 && normal->parameter_ == .5 &&
            maximum->distance_ == 1. && normal->point_ == Point{},
        "local stationary maximum and normal");

    const auto line = Curve::Line({}, {2., 0., 0.}).value();
    const auto limit =
        LocalCurvePoint(line, {3., 1., 0.}, -2., CurveExtremumMode::Minimum, glm::dvec2(.25, .75));
    const auto foot = LocalCurvePoint(line, {.5, 2., 0.}, 3., CurveExtremumMode::Normal);
    Require(
        limit && limit->parameter_ == .75 && limit->point_ == Point(1.5, 0., 0.) && foot &&
            foot->parameter_ == .25 && foot->distance_ == 2. &&
            !LocalCurvePoint(line, {3., 1., 0.}, .5, CurveExtremumMode::Normal),
        "clamped minimum and unbounded normal");

    const auto invalid = std::numeric_limits<double>::quiet_NaN();
    Require(
        !ProjectCurvePoint(line, Point(invalid)).completed_ &&
            !ClosestPoint(line, Point(invalid)) && !LocalCurvePoint(line, {}, invalid) &&
            !LocalCurvePoint(line, {}, .5, CurveExtremumMode::Minimum, glm::dvec2(.75, .25)) &&
            !LocalCurvePoint(line, {}, .5, CurveExtremumMode::Minimum, glm::dvec2(-1., 1.)),
        "invalid projection inputs");
    const auto flat =
        Curve::Create(
            *Basis::Uniform(2), std::array{glm::dvec4(1.), glm::dvec4(1.), glm::dvec4(1.)})
            .value();
    const auto fixed  = LocalCurvePoint(flat, {}, .375);
    const auto single = ProjectCurvePoint(flat, {});
    Require(
        fixed && fixed->parameter_ == .375 && single.completed_ && single.point_ &&
            single.point_->parameter_ == 0. && single.point_->point_ == Point(1.),
        "point-sized curve local seed and global start");
    for (unsigned degree = 1; degree <= 16; ++degree) {
        std::vector<glm::dvec4> controls;
        for (unsigned j = 0; j <= degree; ++j) {
            const double w = 1. + .25 * (j % 3);
            controls.emplace_back(w * j / degree, 0., 0., w);
        }
        const auto segment = Curve::Create(*Basis::Uniform(degree), controls);
        const auto pick    = ClosestPoint(*segment, {.37, 2., 0.});
        Require(pick && glm::distance(pick->point_, Point{.37, 0., 0.}) < 1.e-10, "rational line");
    }
}

/**
 * @brief Checks spatial sketch sweeps, rail degeneracies, exact seams and rejected edits.
 */
void CheckPointPaths() {
    const Point      a{}, b{0., 0., 10.}, c{10., 0., 10.}, e{10., 12., 10.};
    const std::array straight{a, b};
    const std::array turns{a, b, c, e};
    Region           r;
    r.outer_ = {
        {-1., -1.},
        { 1., -1.},
        { 1.,  1.},
        {-1.,  1.}
    };
    const auto solid = SweepPoints(r, turns);
    CheckSweep(solid, 128.);
    Require(
        solid.Counts().faces_ == 14 &&
            glm::distance(solid.Centroid(), Point(5.3125, 2.234375, 8.453125)) < 1.e-12,
        "two bend planes");
    CheckSweep(SweepPoints(r, turns, {.scale_ = 1.25}), 128. * (1. + 1.25 + 1.5625) / 3.);
    auto duct   = r;
    duct.holes_ = {
        {{-.5, -.5}, {.5, -.5}, {.5, .5}, {-.5, .5}}
    };
    CheckSweep(SweepPoints(duct, turns), 96., 1);
    const std::array elbow{a, b, c};
    const auto circle = Curve::Arc(a, {1., 0., 0.}, {0., 0., 1.}, 2. * std::numbers::pi).value();
    CheckSweep(
        SweepPoints(std::array{circle}, std::array{PointPiece{elbow}}), 20. * std::numbers::pi);
    const std::array loop{
        a, b, c, Point{10., 0., -5.},
           Point{ 0., 0., -5.},
           a
    };
    CheckSweep(SweepPoints(r, loop), 200., 1);

    const std::array arc{
        Curve::Arc({5., 0., 10.}, {-5., 0., 0.}, {0., 1., 0.}, .5 * std::numbers::pi).value()};
    const std::array last{
        Point{9., 0., 15.},
        Point{5., 0., 15.}
    };
    const std::array mixed{
        PointPiece{straight},
        PointPiece{.spans_ = arc},
        PointPiece{.points_ = last, .reversed_ = true}
    };
    CheckSweep(SweepPoints(r, mixed), 4. * (14. + 2.5 * std::numbers::pi));

    const std::array fit{
        a, b, Point{1., 0., 19.},
          Point{1., 2., 28.}
    };
    const std::array spline{
        PointPiece{.points_ = fit, .spline_ = true}
    };
    const auto chain    = PathCurves(spline);
    const auto reversed = PathCurves(std::array{
        PointPiece{.points_ = fit, .spline_ = true, .reversed_ = true}
    });
    Require(chain.size() == 3 && reversed.size() == 3, "spline spans");
    for (unsigned i = 0; i < chain.size(); ++i) {
        const auto& span = chain[i];
        Require(span.Point(0.) == fit[i] && span.Point(1.) == fit[i + 1], "spline interpolates");
        for (double t : {.125, .5, .875}) {
            Require(
                glm::distance(*span.Point(t), *reversed[2 - i].Point(1. - t)) < 1.e-12,
                "reversed spline");
        }
    }
    const auto tube = SweepPoints(r, spline);
    Require(tube && tube.Check() && std::abs(tube.Volume() - 113.183404) < 1.e-5, "spatial spline");
    CheckSweep(tube, tube.Volume());
    CheckSweep(SweepPoints(r, spline, {.frame_ = SweepFrame::TRANSLATE}), 112.);
    const std::array joined{
        a, Point{  0.,   0., 20.},
         Point{.625,   0., 32.},
         Point{.125, .375, 44.}
    };
    auto slim = r;
    for (auto& p : slim.outer_) {
        p.x *= .25;
    }
    const auto narrow = SweepPoints(
        slim,
        std::array{
            PointPiece{.points_ = joined, .spline_ = true}
    },
        {.frame_ = SweepFrame::TRANSLATE});
    Require(narrow && narrow.Counts().faces_ == 10, "shared cubic station");
    CheckSweep(narrow, 44.);

    std::vector<std::vector<Point>> guides{
        {{1., 0., 0.}, {2., 0., 10.}}
    };
    CheckSweep(SweepPoints(r, straight, {.rails_ = guides}), 280. / 3.);
    CheckSweep(SweepPoints(r, straight, {.rails_ = guides, .rail_fit_ = RailFit::STRETCH}), 60.);
    guides.push_back({
        {-1., 0.,  0.},
        {-2., 0., 10.}
    });
    CheckSweep(SweepPoints(r, straight, {.rails_ = guides}), 280. / 3.);
    const auto twisted = SweepPoints(r, straight, {.twist_ = 1.57});
    Require(twisted && std::abs(twisted.Volume() - 40.) < 1.e-7, "twisted stock");
    CheckSweep(twisted, twisted.Volume());
    const auto directed = SweepPoints(
        r,
        straight,
        {
            .frame_ = SweepFrame::DIRECTION, .direction_ = {0., 1., 0.},
                 .twist_ = 1.57
    });
    Require(
        directed && std::abs(twisted.Area() - directed.Area()) < 1.e-10, "fixed reference frame");

    const std::array disconnected{PointPiece{straight}, PointPiece{last}};
    const std::array fold{a, b, a};
    const std::array cross{
        a, b, c, Point{ 10., 0., 5.},
           Point{-10., 0., 5.}
    };
    const std::array repeated{a, b, b};
    const std::array bad{
        a, Point{0., 0., std::numeric_limits<double>::infinity()}
    };
    Require(
        PathCurves(disconnected).empty() && !SweepPoints(r, disconnected) &&
            !SweepPoints(r, fold) && !SweepPoints(r, cross) && !SweepPoints(r, repeated) &&
            !SweepPoints(r, bad) &&
            !SweepPoints(
                r,
                straight,
                {
                    .scale_ = 0.
    }) &&
            !SweepPoints(r, straight, {.twist_ = 26.}) &&
            !SweepPoints(
                r, straight, {.frame_ = SweepFrame::DIRECTION, .direction_ = {0., 0., 1.}}) &&
            !SweepPoints(r, straight, {.twist_ = 1., .rails_ = guides}),
        "invalid sketch motions");
    guides[1] = guides[0];
    Require(!SweepPoints(r, straight, {.rails_ = guides}), "collapsed rails");
    guides = {
        {{1., 0., 0.}, {1., 0., 8.}, {1., 1., 4.}, {1., 1., 10.}}
    };
    Require(!SweepPoints(r, straight, {.rails_ = guides}), "ambiguous guide");
    auto broken = std::get<Tensor>(*twisted.Shell().geometry_->surfaces_[2].Form());
    broken.controls_[broken.controls_.size() / 2].x += 4.;
    BodyHistory history;
    Require(
        history.Commit(solid) && history.Commit(twisted) && history.Undo() &&
            !history.Commit(twisted.WithSurface(2, Surface::Nurbs(std::move(broken)))) &&
            !history.Commit(SweepPoints(r, cross)) &&
            &history.Current().Shell() == &solid.Shell() && history.Redo() &&
            &history.Current().Shell() == &twisted.Shell(),
        "path undo and failed edits");
}

/**
 * @brief Checks meridian sweep tolerances, machining direction, disconnected turns and history.
 */
void CheckHelix() {
    constexpr auto kTurn = 2. * std::numbers::pi;
    Region         thread;
    thread.outer_ = {
        {5., 0.},
        {5., 1.},
        {6., 1.},
        {6., 0.}
    };
    thread.frame_.dv_ = {0., 0., 1.};
    Helix h;
    h.turns_         = 2.;
    h.pitch_         = 2.;
    const auto split = SweepHelix(thread, h);
    CheckSweep(split, 11. * kTurn);
    Require(split.Counts().faces_ == 18, "half turn walls");
    /*
     * Imported planes can use a different origin, different reference
     * axes and either face ordering. The motion must come from the walls.
     */
    const auto&              source = split.Shell();
    const auto&              trim   = *source.geometry_;
    std::vector<TrimmedFace> faces;
    std::vector<CurveEdge>   edges;
    for (unsigned i = 0; i < source.faces_.size(); ++i) {
        auto& face    = faces.emplace_back();
        face.surface_ = trim.surfaces_[i];
        if (std::get_if<PlaneForm>(face.surface_.Form())) {
            auto plane = source.faces_[i].plane_;
            plane.origin_ += 3. * plane.du_ + 7. * plane.dv_;
            const auto old = plane.du_;
            plane.du_      = plane.dv_;
            plane.dv_      = -old;
            face.surface_  = Surface::Plane(plane);
        }
        for (const auto& use : split.FaceEdges(i)) {
            face.outer_.push_back(use.vertex_);
        }
    }
    for (unsigned i = 0; i < source.edges_.size(); ++i) {
        if (trim.curves_[i]) {
            const auto pair = source.edges_[i];
            edges.push_back({
                {source.uses_[pair.x].vertex_, source.uses_[pair.y].vertex_},
                *trim.curves_[i]
            });
        }
    }
    std::rotate(faces.begin(), faces.end() - 1, faces.end());
    CheckSweep(Body::FromPatches(source.vertices_, faces, edges), 11. * kTurn);
    h.continuous_flanks_ = true;
    const auto joined    = SweepHelix(thread, h);
    CheckSweep(joined, 11. * kTurn);
    Require(
        joined.Counts().faces_ == 6 && std::abs(joined.Area() - split.Area()) < 1.e-10,
        "joined wall geometry");

    /*
     * Compare the actual chart with an analytic screw at the circular
     * angle corresponding to its rational parameter, including both ends.
     */
    const std::array<glm::dvec2, 3> law{
        {{0., 0.}, {.75, .5}, {2., 0.}}
    };
    h.law_             = law;
    h.tolerance_       = 1.e-5;
    h.pitch_           = -2.;
    const auto tapered = SweepHelix(thread, h);
    CheckSweep(tapered, 11.5 * kTurn);
    const auto& surfaces = tapered.Shell().geometry_->surfaces_;
    for (unsigned f = 1; f + 1 < surfaces.size(); ++f) {
        const auto& net   = std::get<Tensor>(*surfaces[f].Form());
        const auto  u     = net.basis_[0].Range().x;
        const auto  v     = net.basis_[1].Knots();
        const auto  start = surfaces[1 + (f - 1) % 4].Point(u, 0.).value();
        for (unsigned k = 2; k < net.basis_[1].Count(); k += 2) {
            const auto a = v[k], b = v[k + 1];
            for (unsigned j = 0; j <= 16; ++j) {
                const auto t = double(j) / 16.;
                const auto angle =
                    .5 * (a + b) + 2. * std::atan((2. * t - 1.) * std::tan(.25 * (b - a)));
                const auto  turn = angle / kTurn;
                const auto  r    = start.x + .5 * (turn < .75 ? turn / .75 : (2. - turn) / 1.25);
                const Point exact{
                    r * std::cos(angle), r * std::sin(angle), start.z + h.pitch_ * turn};
                const auto p = surfaces[f].Point(u, std::lerp(a, b, t));
                Require(p && glm::distance(*p, exact) <= h.tolerance_, "screw wall error");
            }
        }
    }
    h.law_       = {};
    h.tolerance_ = 1.e-4;
    auto tube    = thread;
    tube.holes_  = {
        {{5.25, .25}, {5.75, .25}, {5.75, .75}, {5.25, .75}}
    };
    CheckSweep(SweepHelix(tube, h), 8.25 * kTurn, 1);
    const auto circle = Curve::Arc({5.5, 0., .5}, {.5, 0., 0.}, {0., 1., 0.}, kTurn);
    CheckSweep(SweepHelix(std::array{circle.value()}, h), 11. * kTurn * std::numbers::pi * .25);
    for (unsigned i = 0; i < 32; ++i) {
        auto       placed = thread;
        const auto frame  = Placement(i);
        placed.frame_     = frame;
        h.axis_           = {frame.origin_, 7. * frame.dv_};
        const auto result = SweepHelix(placed, h);
        Require(
            result && result.Check() && std::abs(result.Volume() - 11. * kTurn) < 1.e-9 &&
                glm::distance(result.Centroid(), frame.origin_ - 1.5 * frame.dv_) < 1.e-9,
            "placed screw");
    }

    /*
     * A corrupted interior pole must not inherit a prior separation proof.
     * Adjacent turns may approach each other but may never touch.
     */
    BodyHistory history;
    auto        corrupt = std::get<Tensor>(*surfaces[1].Form());
    corrupt.controls_[2].x += 3.;
    h.axis_  = {};
    h.pitch_ = 1.;
    Require(
        history.Commit(joined) && history.Commit(tapered) && history.Undo() &&
            !history.Commit(tapered.WithSurface(1, Surface::Nurbs(std::move(corrupt)))) &&
            !history.Commit(SweepHelix(thread, h)) &&
            &history.Current().Shell() == &joined.Shell() && history.Redo() &&
            &history.Current().Shell() == &tapered.Shell(),
        "screw undo");
    h.pitch_ = .9;
    Require(!SweepHelix(thread, h), "overlapping turns");
    h.pitch_ = 1.001;
    Require(bool(SweepHelix(thread, h)), "clear turns");
    h.pitch_ = 0.;
    Require(!SweepHelix(thread, h), "no rise");
    h.pitch_ = 2.;
    const std::array<glm::dvec2, 2> invalid{
        {{0., 0.}, {0., .1}}
    };
    h.law_ = invalid;
    Require(!SweepHelix(thread, h), "duplicate radial knot");
    const std::array<glm::dvec2, 1> collapse{{{1., -5.}}};
    h.law_ = collapse;
    Require(!SweepHelix(thread, h), "axis contact");
    h.law_             = {};
    h.axis_.direction_ = {};
    Require(!SweepHelix(thread, h), "zero axis");
    h.axis_  = {};
    h.turns_ = std::numeric_limits<double>::quiet_NaN();
    Require(!SweepHelix(thread, h), "nonfinite turns");
    h.turns_     = 1.;
    h.tolerance_ = 0.;
    Require(!SweepHelix(thread, h), "zero accuracy");

    /*
     * A narrow tolerance exceeds one chart's control budget. Both sides
     * of each split must share a station without changing the swept mass.
     */
    thread.outer_ = {
        { 5., 0.},
        {5.5, 1.},
        { 6., 0.}
    };
    h.tolerance_          = 1.e-6;
    h.turns_              = 60.;
    const auto longThread = SweepHelix(thread, h);
    Require(
        longThread && longThread.Check() && longThread.Counts().faces_ > 5 &&
            std::abs(longThread.Volume() - 165. * kTurn) < 1.e-8 && longThread.Triangulate(),
        "long screw");
}

/**
 * @brief Checks whole material symmetry, point contacts, multiple frames and atomic extrusion.
 */
void CheckMaterial() {
    const Point  x{1., 0., 0.}, y{0., 1., 0.}, z{0., 0., 1.};
    const Region square{
        {{-2., -2.}, {2., -2.}, {2., 2.}, {-2., 2.}},
        {},
        {}
    };
    const Region diamond{
        {{0., -3.}, {3., 0.}, {0., 3.}, {-3., 0.}},
        {},
        {}
    };
    const Region small{
        {{-1., -1.}, {1., -1.}, {1., 1.}, {-1., 1.}},
        {},
        {}
    };
    const auto joined = RegionUnion(std::array{square, diamond});
    Require(
        joined && joined->size() == 1 && joined->front().outer_.size() == 16, "oblique trim edges");
    const auto star = ExtrudeMaterial(std::array{square, diamond}, -2., 3.);
    Require(star && star->size() == 1, "crossings in material");
    CheckSweep(star->front(), 100.);
    Require(
        MirrorSymmetric(*star, {}, x) == true && MirrorSymmetric(*star, {}, x - y) == true &&
            MirrorSymmetric(*star, {}, z) == false &&
            MirrorSymmetric(*star, {0., 0., .5}, z) == true,
        "mirror planes");
    const auto cube = Box(Point(6.), Point(-3.));
    Require(
        MirrorSymmetric(cube, {}, x - z) == true && MirrorSymmetric(cube, {}, x + y + z) == false,
        "inclined mirror");
    auto shifted           = small;
    shifted.frame_.origin_ = {2., 2., 0.};
    const std::array pinch{small, shifted};
    Require(!RegionUnion(pinch) && !ExtrudeMaterial(pinch, 0., 1.), "point contact");
    auto bridge           = small;
    bridge.frame_.origin_ = {1., 1., 0.};
    const auto connected  = ExtrudeMaterial(std::array{small, shifted, bridge}, 0., 1.);
    Require(connected && connected->size() == 1, "delayed bridge");
    CheckSweep(connected->front(), 10.);
    const std::array pieces{Extrude(small, 1.), Extrude(shifted, 1.), Extrude(bridge, 1.)};
    Require(
        MirrorSymmetric(pieces, {}, x - y) == true &&
            MirrorSymmetric(std::span(pieces).first(2), {}, x - y) == std::nullopt,
        "joint material comparison");

    /*
     * Reflect a central polygon with a pair of offset holes. Its centroid
     * lies on the X mirror, but the cut has nonzero material on both sides.
     */
    Region cut = square;
    cut.holes_ = {
        {{-1.75, -.5}, {-1.75, -1.}, {-1., -1.}, {-1., -.5}},
        {  {1.75, .5},   {1.75, 1.},   {1., 1.},   {1., .5}}
    };
    const auto off = Extrude(cut, 3.);
    Require(off && MirrorSymmetric(off, {}, x) == false, "balanced asymmetric bores");
    const auto shaft = Tube(3., 1., 6.);
    Require(
        MirrorSymmetric(shaft, {}, x + y) == true && MirrorSymmetric(shaft, 3. * z, z) == true &&
            MirrorSymmetric(shaft, 3. * z, x + z) == false &&
            MirrorSymmetric(Frustum(3., 1., 6.), 3. * z, z) == false,
        "axial symmetry");
    for (unsigned i = 0; i < 32; ++i) {
        auto       a = square, b = diamond;
        const auto frame = Placement(i);
        a.frame_ = b.frame_ = frame;
        b.frame_.dv_        = -b.frame_.dv_;
        const auto normal   = glm::cross(frame.du_, frame.dv_);
        const auto operand  = ExtrudeMaterial(std::array{a, b}, -1.5, 3.5);
        Require(operand && operand->size() == 1, "opposite sketch normals");
        const auto& block = operand->front();
        Require(
            block.Check() && std::abs(block.Volume() - 100.) < 1e-9 &&
                glm::distance(block.Centroid(), frame.origin_ + normal) < 1e-10,
            "inclined union");
        Require(
            MirrorSymmetric(block, frame.origin_, frame.du_) == true &&
                MirrorSymmetric(block, frame.origin_ + normal, normal) == true,
            "inclined symmetry");
    }

    shifted.frame_.origin_.z = 1.;
    BodyHistory history;
    Require(
        history.Commit(cube) && history.Commit(star->front()) && history.Undo() &&
            !ExtrudeMaterial(std::array{small, shifted}, 0., 2.) &&
            !ExtrudeMaterial(std::array{square}, 1., 1.) &&
            !ExtrudeMaterial(std::array{square}, 1., 0.) &&
            !ExtrudeMaterial(std::span<const Region>{}, 0., 1.) &&
            !MirrorSymmetric(cube, {}, {}).has_value() &&
            !MirrorSymmetric(Body{}, {}, z).has_value() &&
            &history.Current().Shell() == &cube.Shell() && history.Redo() &&
            &history.Current().Shell() == &star->front().Shell(),
        "invalid material and undo");
}

/**
 * @brief Exercises openings, collapsed walls, inclined neutral planes and undo after failure.
 */
void CheckOffsets() {
    constexpr auto                   pi = std::numbers::pi;
    const Point                      z{0., 0., 1.};
    const auto                       cube = Box(Point(10.));
    const std::array<std::size_t, 1> top{1}, side{3}, bore{4};
    const std::array<std::size_t, 2> both{0, 1};
    const std::array<std::size_t, 4> sides{2, 3, 4, 5};
    const auto                       cup = Shell(cube, top, -1.);
    CheckSweep(cup, 424.);
    CheckSweep(Shell(cube, both, 1.), 440., 1);
    const auto adjacent = Shell(cube, std::array<std::size_t, 2>{1, 3}, -1.);
    CheckSweep(adjacent, 352.);
    Require(
        adjacent.Counts().faces_ == 10 && adjacent.Counts().edges_ == 24, "unbroken planar rims");
    CheckSweep(OffsetFaces(cup, top, 1.), cup.Volume() + 64.);
    CheckSweep(Draft(cube, sides, {}, z, z, std::atan(.1)), 2440. / 3.);
    CheckSweep(Draft(cube, side, {0., 0., 5.}, -z, z, std::atan(.1)), 1000.);
    CheckSweep(
        TransformFace(cube, 3, {1., 0., 0.}, {10., 0., 0.}, {0., 1., 0.}, std::atan(.2)), 1200.);
    const auto same = TransformFace(cube, 1, {1., 2., 0.}, {}, z, .25);
    Require(&same.Shell() == &cube.Shell(), "invariant plane");
    const auto round = Cylinder(5., 10.);
    CheckSweep(Shell(round, top, -1.), 106. * pi);
    CheckSweep(Shell(round, both, 1.), 110. * pi, 1);
    CheckSweep(Draft(round, side, {}, z, z, std::atan(.1)), 610. * pi / 3.);
    CheckSweep(OffsetFaces(Tube(5., 2., 10.), bore, 1.), 240. * pi, 1);
    CheckSweep(Shell(Tube(6., 2., 10.), top, -1.), (320. - 144.) * pi, 1);
    CheckSweep(Thicken(CircularSheet{{}, 5., 3., .5}, -2., true), 32. * pi, 1);
    Region stock{
        {{0., 0.}, {10., 0.}, {10., 10.}, {0., 10.}},
        {{{3., 3.}, {3., 7.}, {7., 7.}, {7., 3.}}},
        {}
    };
    for (unsigned i = 0; i < 12; ++i) {
        stock.frame_      = Placement(i);
        const auto solid  = Extrude(stock, 6.);
        const auto opened = Shell(solid, top, -1.);
        CheckSweep(opened, 504. - 5. * 28., 1);
        const auto sheet = Thicken(stock, -2., true);
        CheckSweep(sheet, 168., 1);
        const auto normal = glm::cross(stock.frame_.du_, stock.frame_.dv_);
        Require(
            std::abs(glm::dot(sheet.Centroid() - stock.frame_.origin_, normal)) < 1e-10,
            "sheet centering");
    }
    /*
     * The inner contour of an L shrinks by twice the setback in both
     * directions. The concave corner must stay sharp and connected.
     */
    const Region elbow{
        {{0., 0.}, {8., 0.}, {8., 4.}, {4., 4.}, {4., 8.}, {0., 8.}},
        {},
        {}
    };
    CheckSweep(Shell(Extrude(elbow, 6.), top, -1.), 288. - 100.);
    CheckSweep(Draft(cube, side, {0., 5., 5.}, {0., 1., 1.}, z, .1), 1000.);
    CheckSweep(Draft(Tube(6., 2., 10.), bore, {}, z, z, std::atan(.1)), (360. - 190. / 3.) * pi, 1);
    const auto cone  = Frustum(5., 4., 10.);
    const auto delta = std::hypot(1., .1);
    CheckSweep(OffsetFaces(cone, side, 1.), 10. * pi * (61. / 3. + 9. * delta + delta * delta));
    CheckSweep(Shell(cone, both, -1.), 10. * pi * (9. * delta - delta * delta), 1);
    CheckSweep(
        Shell(Cylinder(16.086212834961152, 7.796756360228925), top, -1.064052997446018),
        pi * (std::pow(16.086212834961152, 2) * 7.796756360228925 -
              std::pow(16.086212834961152 - 1.064052997446018, 2) *
                  (7.796756360228925 - 1.064052997446018)));
    const auto thin = Shell(cube, top, -.0001);
    Require(
        thin && thin.Check() &&
            std::abs(thin.Volume() - (1000. - 9.9998 * 9.9998 * 9.9999)) < 1e-10,
        "thin wall");
    for (unsigned mask = 0; mask < 64; ++mask) {
        std::vector<std::size_t> open;
        for (unsigned f = 0; f < 6; ++f) {
            if (mask & (1u << f)) {
                open.push_back(f);
            }
        }
        const auto wall      = Shell(cube, open, -1.);
        const bool connected = mask && mask != 63 && mask != 23 && mask != 43 && mask != 60;
        Require(bool(wall) == connected && (!wall || wall.Check()), "opening connectivity");
    }
    BodyHistory history;
    Require(
        history.Commit(cube) && history.Commit(cup) && history.Undo() &&
            !history.Commit(Shell(cube, top, -5.)) && !OffsetFaces(cube, both, -6.) &&
            !OffsetFaces(cube, {}, 1.) && !OffsetFaces(cube, top, 1e7) &&
            !Shell(cube, std::array<std::size_t, 2>{1, 1}, 1.) && !Shell(round, top, -5.) &&
            !Shell(Tube(6., 2., 10.), top, -2.) && !Draft(Body{}, top, {}, z, z, .1) &&
            !Shell(cube, top, std::numeric_limits<double>::quiet_NaN()) &&
            !OffsetFaces(cube, std::array<std::size_t, 1>{6}, 1.) && !Thicken(stock, 0.) &&
            !TransformFace(cube, 1, {}, {}, {}, 0.) &&
            !TransformFace(cube, 1, {0., 0., -11.}, {}, z, 0.) && !Draft(cube, top, {}, z, z, .1) &&
            !Draft(cube, side, {}, z, z, 0.) && !Draft(cube, side, {}, z, z, 1.) &&
            !Draft(round, side, {}, z, z, .5) && &history.Current().Shell() == &cube.Shell() &&
            history.Redo() && &history.Current().Shell() == &cup.Shell(),
        "offset refusal or rollback");
}

/**
 * @brief Verifies straight rolls, corner patches, section limits and immutable history.
 */
void CheckBlends() {
    constexpr double                  kLoss = 1. - std::numbers::pi / 4.;
    constexpr double                  kPi   = std::numbers::pi;
    const auto                        cube  = Box(Point(10.));
    const std::array<std::size_t, 12> all{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    const auto                        full = Fillet(cube, all, 1.);
    CheckSweep(full, 512. + 384. + 24. * kPi + 4. * kPi / 3.);
    Require(
        full.Counts().faces_ == 26 && std::abs(full.Area() - (384. + 52. * kPi)) < 1.e-9,
        "sphere corners and cylinder strips");
    const auto capped = Chamfer(cube, all, 1.);
    CheckSweep(capped, 1000. - 12. * 8. / 2. - 8. * 5. / 6.);
    Require(
        capped.Counts().faces_ == 26 && capped.Shell().edges_.size() == 48 &&
            capped.Shell().vertices_.size() == 24 &&
            std::abs(capped.Area() - (384. + 96. * std::sqrt(2.) + 4. * std::sqrt(3.))) < 1.e-9,
        "SMLib planar chamfer corners");
    const auto mitre = Fillet(cube, std::array<std::size_t, 2>{0, 1}, 1.);
    CheckSweep(mitre, 1000. - 20. * kLoss + 5. / 3. - .5 * kPi);
    CheckSweep(Chamfer(cube, 0, 1.), 995.);
    const std::array<std::size_t, 2> pair{8, 10};
    CheckSweep(FilletEach(cube, pair, std::array{1., 2.}), 1000. - 50. * kLoss);
    CheckSweep(
        BlendEdges(
            cube,
            std::array{
                EdgeBlend{8, BlendKind::ROUND, 1.},
                EdgeBlend{10, BlendKind::DISTANCES, 2., 1.}
    }),
        990. - 10. * kLoss);

    /*
     * The section area lost at a 60 degree convex edge is r^2 times
     * cot(30 degrees) minus the 120 degree circular sector.
     */
    const Region wedge{
        {{0., 0.}, {10., 0.}, {5., 5. * std::sqrt(3.)}},
        {},
        {}
    };
    const auto prism = Extrude(wedge, 6.);
    CheckSweep(Fillet(prism, 6, 1.), prism.Volume() - 6. * (std::sqrt(3.) - kPi / 3.));
    CheckSweep(Chamfer(prism, 6, 1.), prism.Volume() - 1.5 * std::sqrt(3.));

    /*
     * Concave fillets add material at a notch and at an interior square hole.
     */
    const Region notch{
        {{0., 0.}, {8., 0.}, {8., 3.}, {3., 3.}, {3., 8.}, {0., 8.}},
        {},
        {}
    };
    const auto lShape = Extrude(notch, 4.);
    CheckSweep(Fillet(lShape, 15, 1.), 156. + 4. * kLoss);
    CheckSweep(Chamfer(lShape, 15, 1.), 158.);
    const Region ring{
        {{0., 0.}, {10., 0.}, {10., 10.}, {0., 10.}},
        {{{3., 3.}, {3., 7.}, {7., 7.}, {7., 3.}}},
        {}
    };
    const auto plate = Extrude(ring, 4.);
    CheckSweep(Fillet(plate, 20, 1.), 336. + 4. * kLoss, 1);
    const auto tube = Tube(5., 2., 10.);
    CheckSweep(Chamfer(tube, 2, 1.), 210. * kPi - 7. * kPi / 3., 1);
    const auto shaft = Cylinder(5., 10.);
    const auto rim   = Fillet(shaft, 0, 1.);
    CheckSweep(rim, 250. * kPi - 2. * kPi * (5. * kLoss - (5. / 6. - kPi / 4.)));
    Require(
        !Fillet(shaft, 4, 1.) && !Fillet(shaft, 0, 5.) &&
            !FilletEach(shaft, std::array<std::size_t, 2>{0, 1}, std::array{1., 2.}),
        "seam or collapsed rim");

    /*
     * Reconstruct the previous cancellation case and rotate the whole setup.
     */
    const Region stock{
        {{0., 0.},
         {8.407707452950294, 0.},
         {8.407707452950294, 14.195229464457338},
         {0., 14.195229464457338}},
        {},
        {}
    };
    const std::array<std::size_t, 10> edges{11, 2, 1, 9, 3, 6, 5, 4, 7, 10};
    for (unsigned i = 0; i < 16; ++i) {
        auto moved         = stock;
        moved.frame_       = Placement(i);
        const auto operand = Extrude(moved, 7.398725250417931);
        const auto result  = Fillet(operand, edges, 1.1273021162121393);
        Require(
            result && result.Check() && std::abs(result.Volume() - 856.0894486129814) < 1.e-9 &&
                std::abs(result.Area() - 521.2157709020319) < 1.e-9,
            "tilted corner flux");
    }
    BodyHistory history;
    Require(
        history.Commit(cube) && history.Commit(full) && history.Undo() &&
            !history.Commit(Fillet(cube, all, 5.)) && !Chamfer(cube, 12, 1.) &&
            !Chamfer(
                {
    },
                0,
                1.) &&
            !Chamfer(cube, 0, 0.) && !Fillet(cube, 1, std::numeric_limits<double>::quiet_NaN()) &&
            !FilletEach(cube, pair, std::array{1.}) &&
            !Fillet(cube, std::array<std::size_t, 2>{2, 2}, 1.) &&
            !BlendEdges(cube, std::array{EdgeBlend{0, BlendKind::ANGLE, 1., kPi / 2.}}) &&
            &history.Current().Shell() == &cube.Shell() && history.Redo() &&
            &history.Current().Shell() == &full.Shell(),
        "unsafe blend or broken history");
}

/**
 * @brief Checks material selection, disconnected pieces and round features on planar stock.
 */
void CheckBooleans() {
    constexpr auto kPi  = std::numbers::pi;
    const Body     cube = Box(Point(10.));
    const auto     single =
        [](const Body& a, const Body& b, BoolOp op, double volume, unsigned genus = 0) {
            const auto result = Boolean(a, b, op);
            Require(result && result->size() == 1, "boolean component");
            CheckSweep(result->front(), volume, genus);
            return result->front();
        };

    /*
     * Coincident faces disappear, including a split seam that appears on only one operand.
     */
    const auto joined = single(cube, Box(Point(10.), {10., 0., 0.}), BoolOp::UNION, 2000.);
    Require(joined.Counts().faces_ == 6 && joined.Counts().edges_ == 12, "remove internal support");
    const auto same  = Boolean(cube, Box(Point(10.)), BoolOp::CUT);
    const auto apart = Boolean(cube, Box(Point(10.), {20., 0., 0.}), BoolOp::UNION);
    const auto touch = Boolean(cube, Box(Point(10.), {10., 0., 0.}), BoolOp::INTERSECT);
    Require(
        same && same->empty() && apart && apart->size() == 2 && touch && touch->empty(),
        "empty and disjoint set semantics");
    const auto halves = Boolean(cube, Box({4., 20., 20.}, {3., -5., -5.}), BoolOp::CUT);
    Require(halves && halves->size() == 2, "disconnected difference");
    for (const auto& half : *halves) {
        CheckSweep(half, 300.);
    }
    Require(
        !Boolean(cube, Box(Point(10.), {10. - 1.e-13, 0., 0.}), BoolOp::INTERSECT),
        "unresolved overlap mistaken for empty");
    const auto squareBore = single(cube, Box({4., 4., 20.}, {3., 3., -5.}), BoolOp::CUT, 840., 1);
    Require(
        squareBore.IsExtrusion() && squareBore.WithHeight(6.).Volume() == 504.,
        "editable through cut");
    single(squareBore, Box({4., 4., 10.}, {3., 3., 0.}), BoolOp::UNION, 1000.);
    /*
     * The fast prism path must preserve the signed sketch height in a tilted frame.
     * With a shorter tool only the intersected interval moves away from the sketch.
     */
    for (unsigned i = 0; i < 64; ++i) {
        const auto   frame  = Placement(i);
        const auto   normal = glm::cross(frame.du_, frame.dv_);
        const double sign   = i % 2 ? -1. : 1.;
        const Region outer{
            {{0., 0.}, {10., 0.}, {10., 10.}, {0., 10.}},
            {},
            frame
        };
        Region inner{
            {{2., 3.}, {4., 3.}, {4., 7.}, {2., 7.}},
            {},
            frame
        };
        const auto stock = Extrude(outer, 10. * sign);
        inner.frame_.origin_ += 11. * sign * normal;
        const auto hole = single(stock, Extrude(inner, -12. * sign), BoolOp::CUT, 920., 1);
        Require(hole.IsExtrusion() && hole.Height() == 10. * sign, "signed through cut");
        inner.frame_.origin_ = frame.origin_ + 8. * sign * normal;
        const auto common    = single(stock, Extrude(inner, -5. * sign), BoolOp::INTERSECT, 40.);
        const auto center = frame.origin_ + 3. * frame.du_ + 5. * frame.dv_ + (5.5 * sign) * normal;
        Require(
            common.IsExtrusion() && std::abs(common.Height() - 5. * sign) < 1e-11 &&
                glm::distance(common.Centroid(), center) < 1e-11,
            "signed intersection interval");
    }

    const auto mark = SplitFaces(
        cube,
        std::array<std::size_t, 1>{
            1
    },
        {{5., 0., 0.}, {0., 1., 0.}, {0., 0., 1.}});
    Require(bool(mark), "boolean seam fixture");
    single(mark->body_, Box(Point(10.), {10., 0., 0.}), BoolOp::UNION, 2000.);

    /*
     * Polygonal subtraction of a ring creates a second, disconnected island.
     * A reverse-oriented sketch frame must select exactly the same material.
     */
    const Region base{
        {{0., 0.}, {10., 0.}, {10., 10.}, {0., 10.}},
        {},
        {}
    };
    const Region ring{
        {{1., 1.}, {9., 1.}, {9., 9.}, {1., 9.}},
        {{{3., 3.}, {7., 3.}, {7., 7.}, {3., 7.}}},
        {{0., 10., 0.}, {1., 0., 0.}, {0., -1., 0.}}
    };
    const auto islands = RegionBoolean(base, ring, BoolOp::CUT);
    Require(islands && islands->size() == 2, "nested islands");
    CheckSweep(Extrude(islands->front(), 1.), 36., 1);
    CheckSweep(Extrude(islands->back(), 1.), 16.);
    auto shifted             = ring;
    shifted.frame_.origin_.z = 1.;
    Require(
        !RegionBoolean(base, shifted, BoolOp::UNION) && !RegionBoolean({}, ring, BoolOp::CUT),
        "invalid sketch arrangement");

    /*
     * A pair of through bores preserves both original cap loops. A blind
     * bore gets a reversed disk, and a protruding boss receives a free cap.
     */
    const auto drill = Cylinder(
        1.,
        15.,
        {
            {2., 2., -2.}
    });
    const auto first  = single(cube, drill, BoolOp::CUT, 1000. - 10. * kPi, 1);
    const auto second = single(
        first,
        Cylinder(
            2.,
            15.,
            {
                {7., 7., -2.}
    }),
        BoolOp::CUT,
        1000. - 50. * kPi,
        2);
    const auto blind = Cylinder(
        2.,
        10.,
        {
            {5., 5., 5.}
    });
    single(cube, blind, BoolOp::CUT, 1000. - 20. * kPi);
    single(blind, cube, BoolOp::UNION, 1000. + 20. * kPi);
    single(blind, cube, BoolOp::INTERSECT, 20. * kPi);
    single(
        cube,
        Frustum(
            2.,
            1.,
            10.,
            {
                {5., 5., 0.}
    }),
        BoolOp::CUT,
        1000. - 70. * kPi / 3.,
        1);
    const auto plugs = Boolean(drill, cube, BoolOp::CUT);
    Require(plugs && plugs->size() == 2, "two round plugs");
    CheckSweep(plugs->front(), 2. * kPi);
    CheckSweep(plugs->back(), 3. * kPi);
    const auto stock = Cylinder(4., 10.);
    single(
        stock,
        Cylinder(
            2.,
            20.,
            {
                {0., 0., -5.}
    }),
        BoolOp::CUT,
        120. * kPi,
        1);
    single(Frustum(4., 2., 10.), Frustum(2., 4., 10.), BoolOp::INTERSECT, 190. * kPi / 3.);

    /*
     * Contact-only unions and enclosed voids cannot be represented by these
     * single-shell snapshots. Failure must not change history or the inputs.
     */
    BodyHistory history;
    Require(
        history.Commit(cube) && history.Commit(first) && history.Commit(second) && history.Undo(),
        "boolean history");
    Require(
        !Boolean(
            cube,
            Box(Point(10.),
                {
                    10., 10., 0.
    }),
            BoolOp::UNION) &&
            !Boolean(cube, Box(Point(10.), Point(10.)), BoolOp::UNION) &&
            !Boolean(cube, Box(Point(3.), Point(2.)), BoolOp::CUT) &&
            !Boolean(cube, Cylinder(1., 2., {{4., 4., 3.}}), BoolOp::CUT) &&
            !Boolean(cube, Cylinder(2., 12., {{1., 3., -1.}}), BoolOp::CUT) &&
            !Boolean(cube, {}, BoolOp::UNION) && !Boolean(cube, cube, BoolOp(99)) &&
            &history.Current().Shell() == &first.Shell() && history.Redo() &&
            &history.Current().Shell() == &second.Shell() && cube.Volume() == 1000.,
        "unsafe boolean edit");
}

/**
 * @brief Checks side order, openings, multiple components, imprints and atomic failure.
 */
void CheckSplits() {
    const Body      cube = Box({10., 10., 10.});
    const PlaneForm mid{
        {5., 0., 0.},
        {0., 1., 0.},
        {0., 0., 1.}
    };
    const std::array<std::size_t, 6> all{0, 1, 2, 3, 4, 5};
    const auto                       halves = SplitBody(cube, mid);
    Require(halves && halves->back_.size() == 1 && halves->front_.size() == 1, "cube section");
    CheckSweep(halves->back_.front(), 500.);
    CheckSweep(halves->front_.front(), 500.);
    Require(
        halves->back_.front().Centroid().x == 2.5 && halves->front_.front().Centroid().x == 7.5,
        "side order");
    const auto seams = SplitFaces(cube, all, mid);
    Require(
        seams && seams->body_.Counts().faces_ == 10 && seams->body_.Counts().vertices_ == 12 &&
            seams->body_.Counts().edges_ == 20,
        "four imprinted faces");
    CheckSweep(seams->body_, 1000.);
    const auto top = SplitFaces(cube, std::span(all).first(1), mid);
    Require(
        top && top->body_.Counts().faces_ == 7 && top->body_.Counts().vertices_ == 10 &&
            top->body_.Counts().edges_ == 15 && top->added_[0] == 1,
        "shared refinements");
    CheckSweep(top->body_, 1000.);
    const auto repeated = SplitBody(seams->body_, mid);
    Require(repeated && !SplitFaces(seams->body_, all, mid), "cut on existing seams");
    CheckSweep(repeated->front_.front(), 500.);

    /*
     * A diagonal passing through entire old edges and a plane through three corners.
     */
    const auto diagonal = SplitBody(
        cube,
        {
            {},
            {1., 1., 0.},
            {0., 0., 1.}
    });
    const auto corner = SplitBody(
        cube,
        {
            {10.,  0.,  0.},
            { 1., -1.,  0.},
            { 1.,  0., -1.}
    });
    Require(diagonal && corner, "vertex and edge cuts");
    CheckSweep(diagonal->back_.front(), 500.);
    CheckSweep(corner->back_.front(), 1000. / 6.);
    CheckSweep(corner->front_.front(), 5000. / 6.);

    /*
     * An annular cap must retain its hole. A transversal cut opens the hole.
     */
    const auto plate = Extrude(
        Region{
            {{0., 0.}, {10., 0.}, {10., 10.}, {0., 10.}},
            {{{3., 3.}, {7., 3.}, {7., 7.}, {3., 7.}}},
            {}
    },
        4.);
    const auto level = SplitBody(
        plate,
        {
            {0., 0., 1.}
    });
    const auto through = SplitBody(plate, mid);
    Require(level && through, "annular and opened caps");
    CheckSweep(level->back_.front(), 84., 1);
    CheckSweep(level->front_.front(), 252., 1);
    CheckSweep(through->back_.front(), 168.);
    CheckSweep(through->front_.front(), 168.);

    /*
     * A bounded sheet must span all material. Its own hole is permissible
     * only when entirely clear of the required cap, including through bores.
     */
    Region sheet{
        {{-1., -1.}, {11., -1.}, {11., 11.}, {-1., 11.}},
        {{{4., 4.}, {6., 4.}, {6., 6.}, {4., 6.}}},
        {{0., 0., 1.}}
    };
    const auto finite = SplitBodyBySheet(plate, sheet);
    Require(finite && !SplitBodyBySheet(cube, sheet), "bounded tool hole");
    CheckSweep(finite->back_.front(), 84., 1);
    sheet.holes_.clear();
    sheet.outer_ = {
        {-1., -1.},
        {11., -1.},
        {11., 11.},
        { 6., 11.},
        { 6.,  3.},
        { 4.,  3.},
        { 4., 11.},
        {-1., 11.}
    };
    Require(!SplitBodyBySheet(cube, sheet), "concave tool stops inside solid");
    const auto halfPlate = TrimKeep(plate.Profile(), mid, {6., 0., 0.});
    Require(
        halfPlate && halfPlate->size() == 1 && halfPlate->front().holes_.empty() &&
            !TrimKeep(plate.Profile(), mid, mid.origin_) && !TrimKeep(plate.Profile(), {}, {}),
        "open sheet trim");
    CheckSweep(Extrude(halfPlate->front(), 4.), 168.);
    const auto far = SplitBody(
        cube,
        {
            {5., 1.e16, 0.},
            mid.du_, mid.dv_
    });
    Require(far && far->back_.front().Volume() == 500., "distant parameter origin");

    /*
     * Two prongs become independent solids. At the shoulder a coplanar face
     * already covers the strip between their new caps.
     */
    const auto fork = Extrude(
        Region{
            {{0., 0.}, {8., 0.}, {8., 6.}, {6., 6.}, {6., 2.}, {2., 2.}, {2., 6.}, {0., 6.}},
            {},
            {}
    },
        3.);
    for (double y : {2., 4.}) {
        const PlaneForm across{
            {0.,  y, 0.},
            {0., 0., 1.},
            {1., 0., 0.}
        };
        const auto prongs = TrimKeep(fork.Profile(), across, {0., 9., 0.});
        Require(prongs && prongs->size() == 2, "disconnected sheet trim");
        for (const auto& piece : *prongs) {
            CheckSweep(Extrude(piece, 3.), 6. * (6. - y));
        }
        const auto parts = SplitBody(fork, across);
        Require(
            parts && parts->back_.size() == 1 && parts->front_.size() == 2, "multi-solid split");
        CheckSweep(parts->back_.front(), 48. + 12. * (y - 2.));
        for (const auto& part : parts->front_) {
            CheckSweep(part, 6. * (6. - y));
        }
        const std::array<std::size_t, 2> picks{2, 1};
        const auto                       mark = SplitFaces(fork, picks, across);
        Require(mark && mark->added_[0] == 0 && mark->added_[1] == 2, "selection order");
        CheckSweep(mark->body_, 96.);
    }

    /*
     * Tilted analytic cylinders, annuli and cones must keep their exact radius laws.
     */
    constexpr auto kPi   = std::numbers::pi;
    const auto     base  = Placement(31);
    auto           slice = base;
    slice.origin_ += 2. * glm::cross(base.du_, base.dv_);
    slice.dv_ *= -1.;
    const auto tube = SplitBody(Tube(3., 1., 6., base), slice);
    const auto cone = SplitBody(Frustum(4., 1., 6., base), slice);
    const auto rod  = SplitBody(Cylinder(3., 6., base), slice);
    Require(tube && cone && rod, "round axial cuts");
    CheckSweep(tube->front_.front(), 16. * kPi, 1);
    CheckSweep(tube->back_.front(), 32. * kPi, 1);
    CheckSweep(cone->front_.front(), 74. * kPi / 3.);
    CheckSweep(cone->back_.front(), 52. * kPi / 3.);
    CheckSweep(rod->front_.front(), 18. * kPi);
    const std::array<std::size_t, 2> duplicate{0, 0}, outside{0, 6};
    const double                     nan = std::numeric_limits<double>::quiet_NaN();
    Require(
        !SplitBody(
            {
    },
            mid) &&
            !SplitBody(cube, {}) && !SplitBody(cube, {{0., 0., 11.}}) &&
            !SplitBody(cube, {{nan, 0., 0.}}) && !SplitBody(cube, {{}, {}, {}}) &&
            !SplitBody(Cylinder(8., 10.), mid) && !SplitFaces(cube, {}, mid) &&
            !SplitFaces(cube, duplicate, mid) && !SplitFaces(cube, outside, mid),
        "invalid plane or face set");
    BodyHistory history;
    Require(
        history.Commit(cube) && history.Commit(top->body_) && history.Undo() &&
            !SplitBody(history.Current(), {}) && &history.Current().Shell() == &cube.Shell() &&
            history.Redo() && &history.Current().Shell() == &top->body_.Shell(),
        "imprint rollback");
}

/**
 * @brief Exercises caps, poles, annular ledges, a tunnel, rational meridians and undo.
 */
void CheckTurnedParts() {
    constexpr auto pi = std::numbers::pi;
    using Loop        = std::vector<glm::dvec2>;
    const RotationAxis axis{};
    const Loop         cone{
                {0., 0.},
                {4., 0.},
                {0., 5.}
    };
    const Loop bore{
        {1., 0.},
        {4., 0.},
        {4., 1.},
        {3., 1.},
        {3., 3.},
        {2., 4.},
        {1., 4.}
    };
    Region window{
        {{1., 0.}, {6., 0.}, {6., 5.}, {1., 5.}},
        {{{2., 1.}, {4., 1.}, {4., 3.}, {2., 3.}}},
        {{}, {1., 0., 0.}, {0., 0., 1.}}
    };
    const auto       arc = Curve::Arc({4., 0., 0.}, {1., 0., 0.}, {0., -1., 0.}, 2. * pi).value();
    const auto       meridian = Curve::Arc({}, {0., 0., -2.}, {0., -1., 0.}, pi).value();
    const auto       diameter = Curve::Line({0., 0., 2.}, {0., 0., -2.}).value();
    const auto       basis    = Basis::Create(2, std::array{0., 0., 0., 1., 1., 1.}).value();
    const std::array controls{
        glm::dvec4(2., 0., 0., 1.), glm::dvec4(2., 0., 2., 1.), glm::dvec4(0., 0., 2., 1.)};
    const auto arch   = Curve::Create(basis, controls).value();
    const auto radius = Curve::Line({}, {2., 0., 0.}).value();
    const auto close  = Curve::Line({0., 0., 2.}, {}).value();
    for (double t :
         {pi / 12.,
          pi / 4.,
          .5 * pi,
          2. * pi / 3.,
          pi,
          7. * pi / 6.,
          1.5 * pi,
          11. * pi / 6.,
          2. * pi}) {
        const auto full = t == 2. * pi;
        CheckSweep(Revolve(cone, t), 40. * t / 3.);
        CheckSweep(Revolve(bore, t), 109. * t / 6., full);
        CheckSweep(Revolve(std::array{arc}, axis, t), 4. * pi * t, full);
        CheckSweep(
            Revolve(std::array{diameter.Reversed(), meridian.Reversed()}, axis, t), 16. * t / 3.);
        CheckSweep(Revolve(std::array{radius, arch, close}, axis, t), 44. * t / 15.);
        if (!full) {
            CheckSweep(Revolve(window, axis, t), 75.5 * t, 1);
        }
    }
    CheckSweep(Revolve(cone, pi + .022), 40. * (pi + .022) / 3.);
    for (double t : {pi / 180.e6, .5 * pi + 1.e-8, pi + 1.e-8, pi + 1.e-7}) {
        const auto result = Revolve(bore, t);
        Require(
            result && result.Check() && std::abs(result.Volume() - 109. * t / 6.) < 1.e-9,
            "short final quadrant");
    }
    auto flipped = bore;
    std::ranges::reverse(flipped);
    flipped.push_back(flipped.front());
    const auto frame    = Placement(43);
    const auto z        = glm::cross(frame.du_, frame.dv_);
    const auto original = Revolve(flipped, 2. * pi, frame);
    const auto placed   = Revolve(
        Region{
            bore, {},
             {frame.origin_, frame.du_, z}
    },
        {frame.origin_, 7. * z});
    Require(
        original && placed && glm::distance(original.Centroid(), placed.Centroid()) < 1.e-10 &&
            std::abs(original.Volume() - placed.Volume()) < 1.e-10,
        "tilted revolution");
    const auto tangent = Curve::Arc({1., 0., 0.}, {1., 0., 0.}, {0., -1., 0.}, 2. * pi).value();
    Require(!Revolve(std::array{tangent}, axis), "tangent ring pinch");
    const Loop pinch{
        {1., 0.},
        {3., 0.},
        {3., 5.},
        {1., 5.},
        {0., 2.}
    };
    const Loop crossing{
        {1., 0.},
        {4., 3.},
        {1., 3.},
        {4., 0.}
    };
    Require(
        !Revolve(window, axis) && !Revolve(pinch) && !Revolve(crossing) &&
            !Revolve(Loop{
                {-1., 0.},
                { 1., 0.},
                { 1., 1.}
    }) &&
            !Revolve(window, RotationAxis{{}, {}}, pi) &&
            !Revolve(window, RotationAxis{{}, {0., 1., 0.}}, pi) &&
            !Revolve(std::array{radius, arch}, axis) && !Revolve(cone, 0.) && !Revolve(cone, -1.) &&
            !Revolve(cone, 1.e-10) && !Revolve(cone, 7.) &&
            !Revolve(cone, std::numeric_limits<double>::quiet_NaN()),
        "invalid meridian accepted");
    BodyHistory history;
    Require(
        history.Commit(original) && history.Commit(placed) && history.Undo() &&
            &history.Current().Shell() == &original.Shell() && !history.Commit(Revolve(pinch)) &&
            history.Redo() && &history.Current().Shell() == &placed.Shell(),
        "turn rollback");
}

/**
 * @brief Checks tapered walls against independent slice integrals and exact rim extrema.
 * @param i Dimension and placement index.
 * @param samples Emit every checked body in native STEP form.
 */
void CheckFrustum(unsigned i, bool samples) {
    const auto   frame = Placement(i);
    const auto&  x     = frame.du_;
    const auto&  y     = frame.dv_;
    const auto   z     = glm::normalize(glm::cross(x, y));
    const double small = .45 + .017 * (i % 83);
    const double large = small + .1 + .015 * (i % 79);
    const double a = i % 2 ? small : large, b = i % 2 ? large : small;
    const double h      = .75 + .059 * (i % 101);
    const auto   body   = Frustum(a, b, h, frame);
    const auto   line   = RevolutionAxis(body);
    const auto   normal = glm::normalize(glm::cross(frame.du_, frame.dv_));
    const auto   apex   = frame.origin_ - normal * (a * h / (b - a));
    Require(
        line && glm::distance(line->origin_, apex) < 1e-9 &&
            glm::distance(
                line->origin_ + line->direction_ * (a * h / std::abs(b - a)), frame.origin_) <
                1e-9 &&
            glm::distance(line->direction_, b > a ? normal : -normal) < 1e-10,
        "coaxial frustum with apex origin and recovered base centre");
    Require(
        body && body.Check() && body.Counts().faces_ == 4 && body.Counts().edges_ == 6 &&
            body.Counts().vertices_ == 4,
        "frustum shell");

    /*
     * Integrate r(t)^2, t*r(t)^2, t^2*r(t)^2 and r(t)^4 on [0,1].
     * Subtract the squared center height for the transverse inertia.
     */
    const auto d      = b - a;
    const auto square = (a * a + a * b + b * b) / 3.;
    const auto first  = (a * a + 2. * a * b + 3. * b * b) / 12.;
    const auto second = (a * a + 3. * a * b + 6. * b * b) / 30.;
    const auto fourth =
        (a * a * a * a + a * a * a * b + a * a * b * b + a * b * b * b + b * b * b * b) / 5.;
    const auto height     = h * first / square;
    const auto volume     = std::numbers::pi * h * square;
    const auto area       = std::numbers::pi * (a * a + b * b + (a + b) * std::hypot(h, d));
    const auto axial      = .5 * std::numbers::pi * h * fourth;
    const auto transverse = .5 * axial + volume * (h * h * second / square - height * height);
    Require(
        std::abs(body.Volume() - volume) < 1e-10 && std::abs(body.Area() - area) < 1e-10 &&
            glm::distance(body.Centroid(), frame.origin_ + height * z) < 1e-10,
        "frustum mass");
    const auto tensor = body.Inertia().value();
    Require(
        glm::length(tensor * x - transverse * x) < 1e-9 &&
            glm::length(tensor * y - transverse * y) < 1e-9 &&
            glm::length(tensor * z - axial * z) < 1e-9,
        "frustum inertia");
    const auto bounds = body.Bounds(1e-9).value();
    for (int j = 0; j < 3; ++j) {
        const auto delta = std::hypot(x[j], y[j]);
        const auto low   = frame.origin_[j] + std::min(-a * delta, h * z[j] - b * delta);
        const auto high  = frame.origin_[j] + std::max(a * delta, h * z[j] + b * delta);
        Require(
            std::abs(bounds.first[j] - low) < 1.1e-9 && std::abs(bounds.second[j] - high) < 1.1e-9,
            "frustum extrema");
    }
    for (unsigned face : {2u, 3u}) {
        const auto& wall    = body.Shell().geometry_->surfaces_[face];
        const auto* support = wall.LinearSupport();
        Require(
            support && support->radius_ == a && support->end_radius_ == b &&
                !wall.CylinderSupport() && !body.ExactCylinderFace(face),
            "taper classification");
    }
    const auto tolerance = large * .006;
    const auto mesh      = body.Triangulate(tolerance, frame.origin_);
    Require(std::abs(Audit(body, mesh, tolerance) - volume) < area * tolerance, "frustum mesh");
    if (samples || i % 16 == 0) {
        std::string step;
        Require(
            SaveGeometry(body, GeometryFormat::STEP, step) &&
                step.find("CONICAL_SURFACE") != step.npos,
            "frustum support");
        const auto copy = LoadGeometry(step);
        Require(
            copy && copy.bodies_.size() == 1 && copy.bodies_[0].Check() &&
                std::abs(copy.bodies_[0].Volume() - volume) < 1e-9,
            "frustum STEP");
        BodyHistory history;
        Require(
            history.Commit(body) && history.Commit(copy.bodies_[0]) && history.Undo() &&
                &history.Current().Shell() == &body.Shell() && !history.Commit(Frustum(a, b, -h)) &&
                history.Redo() && &history.Current().Shell() == &copy.bodies_[0].Shell(),
            "frustum rollback");
        if (samples) {
            Emit(i, body, step);
        }
    }
}

/**
 * @brief Tests curved two-edge caps and exact cylinder moments in arbitrary orientations.
 * @param i Deterministic shape and placement index.
 * @param samples Export all native files for a second kernel.
 * @param hollow Include a through bore with two reversed cylindrical walls.
 */
void CheckCylinder(unsigned i, bool samples, bool hollow) {
    const double r = .25 + .034 * (i % 83), h = .625 + .061 * (i % 101);
    const auto   frame  = Placement(i);
    const auto&  x      = frame.du_;
    const auto&  y      = frame.dv_;
    const auto&  origin = frame.origin_;
    const auto   z      = glm::normalize(glm::cross(x, y));
    const auto   bore   = hollow ? r * (.2 + .01 * (i % 61)) : 0.;
    const auto   body = hollow ? Tube(r, bore, h, {origin, x, y}) : Cylinder(r, h, {origin, x, y});
    const auto   line = RevolutionAxis(body);
    Require(
        line && glm::distance(line->origin_, origin) < 1e-9 &&
            glm::length(glm::cross(line->direction_, glm::cross(x, y))) < 1e-10,
        "coaxial cylinder");
    const unsigned rings = hollow ? 2 : 1, faces = 2 + 2 * rings;
    const auto&    shell = body.Shell();
    Require(
        body && body.Check() && shell.geometry_ && shell.vertices_.size() == 4 * rings &&
            shell.edges_.size() == 6 * rings && shell.faces_.size() == faces &&
            shell.uses_.size() == 12 * rings,
        "cylinder incidence");
    for (unsigned cap = 0; cap < 2; ++cap) {
        const auto edges = body.FaceEdges(cap);
        const auto loops = body.FaceLoops(cap);
        Require(loops.size() == rings && edges.size() == 2 * rings, "annular cap loops");
        for (unsigned k = 0; k < rings; ++k) {
            const auto ring = edges.subspan(2 * k, 2);
            Require(loops[k].size_ == 2 && ring[0].edge_ != ring[1].edge_, "two distinct cap arcs");
            const auto a = shell.EdgePoint(ring[0].edge_, .5).value();
            const auto b = shell.EdgePoint(ring[1].edge_, .5).value();
            Require(
                std::abs(glm::distance(a, b) - 2. * (k ? bore : r)) < 1e-11,
                "opposite rim midpoints");
        }
    }

    /*
     * Evaluate the analytic integral independently in the three principal axes.
     * The exact support extent generally occurs between the B-rep vertices.
     */
    const double disk = std::numbers::pi * (r - bore) * (r + bore), volume = disk * h;
    const double wall = std::numbers::pi * r * h, inner = std::numbers::pi * bore * h;
    const auto   center = origin + (.5 * h) * z;
    Require(
        std::abs(body.Volume() - volume) < 1e-10 &&
            std::abs(body.Area() - 2. * (disk + wall + inner)) < 1e-10 &&
            glm::distance(body.Centroid(), center) < 1e-10,
        "cylinder moments");
    for (unsigned face = 0; face < faces; ++face) {
        Require(
            std::abs(
                body.FaceArea(face).value() - (face < 2   ? disk
                                               : face < 4 ? wall
                                                          : inner)) < 1e-10,
            "cylinder face area");
    }
    for (unsigned face = 2; face < faces; ++face) {
        const auto pick   = body.ExactCylinderFace(face);
        const auto extent = body.CylinderAxialExtent(face);
        Require(
            pick && extent && extent->within_tolerance_ && extent->range_ == pick->range_ &&
                glm::distance(pick->axis_, z) < 1e-12 &&
                glm::distance(pick->axis_point_, origin) < 1e-12 &&
                pick->radius_ == (face < 4 ? r : bore) && pick->internal_ == (face >= 4) &&
                glm::distance(pick->range_, glm::dvec2(0., h)) < 1e-11 &&
                body.CylinderAngleInV(face) == false,
            "exact cylinder face");
    }
    Require(
        !body.CylinderAngleInV(1) && !body.CylinderAngleInV(faces) &&
            !body.CylinderAxialExtent(0) && !body.CylinderAxialExtent(2, 0.) &&
            !body.CylinderAxialExtent(2, std::numeric_limits<double>::infinity()) &&
            !body.ExactCylinderFace(faces) && !body.ExactCylinderFace(2, -1.) &&
            !Body{}.ExactCylinderFace(2),
        "invalid cylinder query");
    const auto matrix     = body.Inertia().value();
    const auto sum        = r * r + bore * bore;
    const auto transverse = volume * (3. * sum + h * h) / 12.;
    Require(
        glm::length(matrix * x - transverse * x) < 1e-9 &&
            glm::length(matrix * y - transverse * y) < 1e-9 &&
            glm::length(matrix * z - (.5 * volume * sum) * z) < 1e-9,
        "cylinder inertia");
    const auto box = body.Bounds(1e-9);
    Require(bool(box), "cylinder bounds");
    for (int axis = 0; axis < 3; ++axis) {
        const auto extent = r * std::hypot(x[axis], y[axis]) + .5 * h * std::abs(z[axis]);
        Require(
            std::abs(box->first[axis] - (center[axis] - extent)) < 1.1e-9 &&
                std::abs(box->second[axis] - (center[axis] + extent)) < 1.1e-9,
            "cylinder extrema");
    }
    const auto tolerance = .004 * r;
    const auto mesh      = body.Triangulate(tolerance, origin);
    const auto measured  = Audit(body, mesh, tolerance, hollow ? 1 : 0);
    Require(std::abs(measured - volume) <= tolerance * body.Area(), "cylinder mesh volume");
    if (samples || i % 16 == 0) {
        std::string step;
        Require(
            SaveGeometry(body, GeometryFormat::STEP, step) &&
                step.find("CYLINDRICAL_SURFACE") != step.npos,
            "analytic STEP wall");
        const auto copy = LoadGeometry(step);
        Require(
            copy && copy.bodies_.size() == 1 && copy.bodies_[0].Check() &&
                std::abs(copy.bodies_[0].Volume() - volume) < 1e-10,
            "cylinder read");
        const auto& imported = copy.bodies_[0];
        Require(
            imported.Counts().faces_ == faces && imported.FaceLoops(0).size() == rings &&
                imported.FaceLoops(1).size() == rings,
            "retained bore");
        for (unsigned face = 2; face < faces; ++face) {
            const auto pick = imported.ExactCylinderFace(face);
            Require(
                pick && pick->internal_ == (face >= 4) && pick->radius_ == (face < 4 ? r : bore),
                "cylinder support");
        }
        BodyHistory history;
        Require(
            history.Commit(body) && history.Commit(imported) && history.Undo() &&
                &history.Current().Shell() == &shell && !history.Commit(Cylinder(r, -h)) &&
                history.Redo() && &history.Current().Shell() == &imported.Shell(),
            "cylinder rollback");
        if (samples) {
            Emit(i, body, step);
        }
    }
}

/**
 * @brief Exercises exact seam relocation, clamped knots, interior cuts and unequal weights.
 */
void CheckSeams() {
    const auto circle = Curve::Arc({}, {2., 0., 0.}, {0., 0., 1.}, 2. * std::numbers::pi).value();
    const auto line   = Curve::Line({}, {1., 0., 0.}).value();
    Require(
        !line.Restart(.5) && !circle.Restart(0.) && !circle.Restart(1.), "invalid curve restart");
    const auto       space = Basis::Uniform(2).value();
    const std::array controls{
        glm::dvec4(2., 0., 0., 1.), glm::dvec4(0., 3., 0., 1.), glm::dvec4(4., 0., 0., 2.)};
    const auto weighted = Curve::Create(space, controls).value();
    for (const auto* curve : {&circle, &weighted}) {
        for (unsigned i = 1; i < 64; ++i) {
            const double t    = i / 64.;
            const auto   turn = curve->Restart(t);
            Require(turn && turn->Space().Range() == glm::dvec2(t, t + 1.), "new domain");
            for (unsigned j = 0; j <= 256; ++j) {
                const auto u = t + j / 256.;
                const auto p = curve->Point(u > 1. ? u - 1. : u);
                const auto q = turn->Point(u);
                Require(p && q && glm::distance(*p, *q) < 1e-12, "restart shape");
            }
        }
    }
    Require(
        !Cylinder(0., 2.) && !Cylinder(2., 0.) && !Cylinder(-2., 1.) &&
            !Cylinder(
                1.,
                1.,
                {
                    {},
                    {1., 0., 0.},
                    {1., 0., 0.}
    }),
        "invalid cylinder");
    Require(
        !Tube(1., 0., 2.) && !Tube(1., 1., 2.) && !Tube(1., 2., 2.) && !Tube(1., .1, -2.) &&
            !Tube(1., std::numeric_limits<double>::quiet_NaN(), 2.),
        "invalid bore");
    Require(
        !Frustum(1., 0., 1.) && !Frustum(0., 1., 1.) && !Frustum(1., 2., 0.) &&
            !Frustum(1., std::numeric_limits<double>::infinity(), 2.) &&
            Frustum(2., 2., 3.).ExactCylinderFace(2),
        "invalid or cylindrical frustum");
    const auto  slight    = Frustum(1., 1. + 1e-13, 1.);
    std::string unchanged = "original";
    Require(
        slight && !SaveGeometry(slight, GeometryFormat::STEP, unchanged) && unchanged == "original",
        "unrepresentable taper preserves the destination");
    const auto thin = Tube(2., 1.9999, 4.);
    Require(
        thin && thin.Check() &&
            std::abs(thin.Volume() - std::numbers::pi * 4. * .0001 * 3.9999) < 1e-11,
        "thin annulus");
    const auto thinVolume = Audit(thin, thin.Triangulate(.002), .002, 1);
    Require(std::abs(thinVolume / thin.Volume() - 1.) < .01, "thin annulus mesh");
    const auto cylinder = Cylinder(1., 2.);
    auto       shell    = cylinder.Shell();
    shell.faces_.front().plane_.dv_ *= -1.;
    Require(!shell.Check() && cylinder.Check(), "detached outward frame");
    shell = cylinder.Shell();
    Require(shell.IsClosedManifold(), "cylinder base");
    shell.uses_[0].edge_ = shell.uses_[1].edge_;
    Require(!shell.Check(), "coincident cap identities");
}

/**
 * @brief Exercises rational seams, large direction scales and three distinct cubic roots.
 */
void SurfaceLines() {
    const Point               x{1., 0., 0.}, z{0., 0., 1.};
    const auto                basis = *Basis::Uniform(2);
    std::array<glm::dvec4, 9> roof;
    for (unsigned j = 0; j < 3; ++j) {
        for (unsigned i = 0; i < 3; ++i) {
            roof[3 * j + i] = {2. * i, 1.5 * j, i == 1 && j == 1 ? 4. : 2., 1.};
        }
    }
    const auto              support = Surface::Nurbs(basis, basis, roof);
    Detail::TensorEvaluator patch(*support.ControlNet());
    const Point             from{7.576465596697204, .050089515621626335, 2.0328354625287304};
    for (unsigned i : {1u, 2u, 1u}) {
        const Point low{from.x - (i + 1) - 4.e-5, i * .25, 0.};
        const Point high{from.x - i + 4.e-5, (i + 1) * .25, .5};
        const auto  meeting = Detail::LineSolve{patch, from, -x, low, high, 1.e-5}.Intersect();
        Require(
            meeting && std::abs(meeting->parameter_ - (from.x - 2.)) < 1.e-10 &&
                std::abs(meeting->uv_.x - .5) < 1.e-10 &&
                std::abs(meeting->uv_.y - .0166965050079) < 1.e-10,
            "SMLib local near-tangent solution, case 329");
    }
    const auto                      high = *Basis::Uniform(16);
    std::array<glm::dvec4, 17 * 17> plane;
    for (unsigned j = 0; j < 17; ++j) {
        for (unsigned i = 0; i < 17; ++i) {
            plane[17 * j + i] = {double(i), double(j), 1., 1.};
        }
    }
    const auto        flat = Surface::Nurbs(high, high, plane);
    LineIntersections buffer;
    Require(
        IntersectSurfaceLine(flat, {3., 5., 0.}, z, buffer) && buffer.points_.size() == 1 &&
            std::abs(buffer.points_[0].parameter_ - 1.) < 1.e-11,
        "degree sixteen hull");
    Require(
        IntersectSurfaceLine(support, {0., 0., 2.}, x, buffer) && buffer.points_.empty() &&
            buffer.intervals_.size() == 1,
        "replace hits with interval");
    Require(
        IntersectSurfaceLine(
            support, {0., 2.8586625577612628, 2.}, {0., .20027365457730276, 0.}, buffer) &&
            buffer.points_.empty() && buffer.intervals_.size() == 1 &&
            buffer.intervals_.front().second.parameter_ == .14133744223873709 &&
            buffer.intervals_.front().second.uv_ == glm::dvec2(0., 1.),
        "SMLib local overlap with smaller start deviation");
    SurfaceLineQuery clipped;
    clipped.through_   = {2.8088339416745844, 0., 2.};
    clipped.direction_ = x;
    clipped.interval_  = glm::dvec2(-3.067100969166892, 1.8596988011607642);
    const auto full    = IntersectSurfaceLine(support, clipped);
    Require(
        full && full->points_.empty() && full->intervals_.size() == 1 &&
            full->intervals_.front().first.parameter_ == -2.8088339416745844 &&
            full->intervals_.front().second.parameter_ == 1.1911660583254151,
        "analytic boundary projection preserves edited spline parameters");
    clipped.through_   = {0., 2.6545010609623354, 2.};
    clipped.direction_ = {0., 1., 0.};
    clipped.interval_  = glm::dvec2(.1582539870484494, .9026186891238375);
    Require(
        IntersectSurfaceLine(support, clipped, buffer) && buffer.points_.empty() &&
            buffer.intervals_.size() == 1 &&
            buffer.intervals_.front().second.parameter_ == .34549893903766471,
        "bounded local refinement with a shared start");
    clipped.through_  = {0., 2.938454984097275, 2.};
    clipped.interval_ = glm::dvec2(-.8215547478273604, .2797760681002668);
    Require(
        IntersectSurfaceLine(support, clipped, buffer) && buffer.points_.empty() &&
            buffer.intervals_.size() == 1 &&
            buffer.intervals_.front().second.parameter_ == .0615450159027251,
        "a different local start keeps the global exit");
    clipped.through_   = {1.8589686751510794, 0., 2.};
    clipped.direction_ = -x;
    clipped.interval_  = glm::dvec2(-2.85348897146543, -2.1140959768194922);
    Require(
        IntersectSurfaceLine(support, clipped, buffer) && buffer.points_.empty() &&
            buffer.intervals_.size() == 1 &&
            buffer.intervals_.front().second.uv_ == glm::dvec2(.9932661629926429, 0.),
        "short reversed overlap projects line endpoints onto the iso curve");
    clipped.through_  = {1.8699099097797616, 3., 2.};
    clipped.interval_ = glm::dvec2(-2.130093518951747, .30090487567856616);
    Require(
        IntersectSurfaceLine(support, clipped, buffer) && buffer.points_.empty() &&
            buffer.intervals_.size() == 1 &&
            buffer.intervals_.front().first.parameter_ == clipped.interval_->x &&
            buffer.intervals_.front().first.uv_ == glm::dvec2(1.) &&
            buffer.intervals_.front().second.uv_ == glm::dvec2(.39225040134242184, 1.),
        "extend the first short drop past the adjacent corner");
    const auto checkDrop =
        [&](double start, double direction, double first, double last, double u0, double u1) {
            Require(
                IntersectSurfaceLine(support, {start, 0., 2.}, direction * x, buffer) &&
                    buffer.points_.empty() && buffer.intervals_.size() == 1,
                "straight boundary drop");
            const auto& [a, b] = buffer.intervals_.front();
            Require(
                a.parameter_ == first && b.parameter_ == last && a.uv_ == glm::dvec2(u0, 0.) &&
                    b.uv_ == glm::dvec2(u1, 0.),
                "SMLib boundary break order and derivative scale");
        };
    checkDrop(
        .40386552783018725, .9038701341320092, 0., 1., .10096638195754681, .35096638195754676);
    checkDrop(
        1.9876176590292562, .6885544467875764, 0., 1., .49690441475731401, .74690441475731395);
    checkDrop(
        4.776145884969315, -.7265657919378117, .77614588496931569, 1., 1., .94403647124232892);
    checkDrop(
        .12018349002995077,
        -.4901548690836731,
        0.,
        .12018349002995075,
        .030045872507487692,
        3.4694469519536142e-18);
    checkDrop(3.6202324656730784, 1., 0., .37976753432692156, .90505811641826961, 1.);
    Require(
        !IntersectSurfaceLine(flat, Point(0.), Point(0.), buffer) && buffer.points_.empty() &&
            buffer.intervals_.empty(),
        "clear unresolved query");
    const auto wall = Surface::Axial({AxialKind::LINEAR, 4., 4., 3.}).ToNurbs();
    for (unsigned i = 0; i < 512; ++i) {
        const double y      = i ? 3.9 * std::sin(.47 * i) : 0.;
        const double radius = std::sqrt(16. - y * y);
        const Point  origin{.5, y, 1.};
        const auto   hits = IntersectSurfaceLine(wall, origin, (i % 2 ? 1.e-100 : 1.e100) * x);
        Require(
            hits && hits->points_.size() == 2 && hits->intervals_.empty() &&
                std::abs(hits->points_[0].parameter_ + .5 + radius) < 1.e-10 &&
                std::abs(hits->points_[1].parameter_ + .5 - radius) < 1.e-10,
            "rational wall seam and chord");
    }
    std::array<glm::dvec4, 8>       net;
    constexpr std::array<double, 4> heights{-9., 13., -13., 9.};
    for (unsigned j = 0; j < 2; ++j) {
        for (unsigned i = 0; i < 4; ++i) {
            net[4 * j + i] = {double(i), double(j), heights[i], 1.};
        }
    }
    const auto  wave = Surface::Nurbs(*Basis::Uniform(3), *Basis::Uniform(1), net);
    const Point o{1.5, .4, 0.};
    const auto  three = IntersectSurfaceLine(wave, o, x);
    Require(three && three->points_.size() == 3 && three->intervals_.empty(), "three cubic roots");
    for (unsigned i = 0; i < 3; ++i) {
        const auto& h  = three->points_[i];
        const auto  uv = h.uv_;
        Require(
            glm::distance(wave.Point(uv.x, uv.y).value(), h.point_) < 1.e-11 &&
                std::abs(h.parameter_ - .75 * (int(i) - 1)) < 1.e-12 && h.deviation_ < 1.e-11,
            "cubic residual");
    }
    net[1].w             = -1.;
    const auto signedNet = Surface::Nurbs(*Basis::Uniform(3), *Basis::Uniform(1), net);
    Require(
        !IntersectSurfaceLine(signedNet, o, z) && !IntersectSurfaceLine(wave, o, Point(0.)) &&
            !IntersectSurfaceLine(wave, o, x, 0.) && !IntersectSurfaceLine(wave, o, x, NAN) &&
            !IntersectSurfaceLine(wave, Point(NAN), x) && !IntersectSurfaceLine({}, o, x),
        "invalid and unsupported line inputs");
}

/**
 * @brief Varies dimensions, orientation, curvature and placement against exact moments.
 * @param i Deterministic shape index.
 * @param samples Emit all exact STEP documents for independent SolidCore measurement.
 * @param lines Emit control nets and signed hits for the independent SMLib replay.
 * @param strict Require the analytic crossings on the original net as well.
 */
void Trial(unsigned i, bool samples, bool lines = false, bool strict = false) {
    const auto   a = 2. + .043 * (i % 37), b = 1.75 + .05 * (i % 43), h = 2. + .11 * (i % 53);
    const auto   d     = .125 + .013 * (i % 79);
    const double angle = .017 * i;
    const Point  x{std::cos(angle), std::sin(angle), 0.};
    const Point  y{-x.y, x.x, 0.};
    const Point  z{0., 0., 1.};
    const Point  o{23. * std::sin(angle), 19. * std::cos(angle), 4. * std::sin(2. * angle)};
    std::array<Point, 8> p{o, o + a * x, o + a * x + b * y, o + b * y};
    for (unsigned j = 0; j < 4; ++j) {
        p[j + 4] = p[j] + h * z;
    }
    const auto original = Roof(p, d * z);
    const auto body     = Build(p, original);
    Require(body && body.Check() && !body.IsExtrusion() && body.Triangles().empty(), "roof");
    const auto start = o + .5 * b * y + (h + .1875 * d) * z;
    const auto raw   = BodyQuery(body).FaceLineHits(5, start, 3. * x);
    if (lines) {
        const auto direction = 3. * x;
        std::cout << i << ' ' << a << ' ' << start.x << ' ' << start.y << ' ' << start.z << ' '
                  << direction.x << ' ' << direction.y << ' ' << direction.z;
        for (const auto& pole : original.ControlNet()->controls_) {
            std::cout << ' ' << pole.x << ' ' << pole.y << ' ' << pole.z;
        }
        std::cout << ' ' << (raw ? int(raw->size()) : -1);
        if (raw) {
            for (const auto& hit : *raw) {
                std::cout << ' ' << hit.parameter_ << ' ' << hit.uv_.x << ' ' << hit.uv_.y;
            }
        }
        std::cout << '\n';
        return;
    }
    /*
     * Original GlobalLineIntersect misses both roots on these unrefined nets.
     * Regenerate with roof-lines.py against USD BRep 3fd5b954. Always test a
     * second representation with one explicit knot, regardless of the raw result.
     */
    constexpr std::array<unsigned, 126> kReferenceMisses{
        0,   1,   2,   3,   79,  80,  81,  82,  83,  84,  85,  158, 159, 160, 161, 162, 163, 164,
        165, 166, 167, 168, 169, 170, 237, 238, 239, 240, 241, 242, 243, 244, 245, 246, 247, 248,
        316, 317, 318, 319, 320, 321, 322, 323, 324, 325, 326, 327, 395, 396, 397, 398, 399, 400,
        401, 402, 403, 404, 405, 474, 475, 476, 477, 478, 479, 480, 553, 554, 555, 556, 557, 558,
        632, 633, 634, 635, 636, 637, 638, 639, 640, 641, 642, 643, 711, 712, 713, 714, 715, 716,
        717, 718, 719, 720, 721, 790, 791, 792, 793, 794, 795, 796, 797, 798, 799, 800, 869, 870,
        871, 872, 873, 874, 875, 876, 877, 878, 948, 949, 950, 951, 952, 953, 954, 955, 956, 957};
    const auto analytic = [&](const auto& hits) {
        return hits && hits->size() == 2 && std::abs(hits->front().parameter_ - .25 * a) < 1.e-10 &&
               std::abs(hits->back().parameter_ - .75 * a) < 1.e-10 &&
               glm::distance(hits->front().uv_, glm::dvec2(.25, .5)) < 1.e-10 &&
               glm::distance(hits->back().uv_, glm::dvec2(.75, .5)) < 1.e-10;
    };
    const bool miss = std::ranges::binary_search(kReferenceMisses, i);
    Require(miss ? raw && raw->empty() : analytic(raw), "unrefined SMLib roof crossings");
    /*
     * Bound the same unedited support by signed segment distances before
     * computing the initial tangent-plane guesses.
     */
    SurfaceLineQuery request;
    request.through_   = start;
    request.direction_ = 3. * x;
    LineIntersections bounded;
    for (int side = 0; side < 2; ++side) {
        const double u    = .25 + .5 * side;
        request.interval_ = glm::dvec2(.5 * a * side, .5 * a * (side + 1));
        Require(
            IntersectSurfaceLine(original, request, bounded) && bounded.points_.size() == 1 &&
                bounded.intervals_.empty() &&
                std::abs(bounded.points_[0].parameter_ - a * u) < 1.e-10 &&
                glm::distance(bounded.points_[0].uv_, glm::dvec2(u, .5)) < 1.e-10,
            "two bounded searches recover the unedited analytic roof crossings");
    }
    if (!i) {
        request.interval_ = glm::dvec2(1., 0.);
        Require(
            !IntersectSurfaceLine(original, request, bounded) && bounded.points_.empty() &&
                bounded.intervals_.empty(),
            "invalid distance interval clears the buffer");
        request.interval_.reset();
        request.bounds_ = std::array{glm::dvec2(0., .5), glm::dvec2(0., 1.)};
        request.ray_    = true;
        const auto left = IntersectSurfaceLine(original, request);
        Require(
            left && left->points_.size() == 1 &&
                std::abs(left->points_[0].parameter_ - .25 * a) < 1.e-10,
            "bounded positive ray");
        request.direction_ = -x;
        const auto away    = IntersectSurfaceLine(original, request);
        Require(away && away->points_.empty() && away->intervals_.empty(), "backward ray");
        for (const auto bad :
             {glm::dvec2(-1., .5),
              glm::dvec2(0., 1.1),
              glm::dvec2(1.),
              glm::dvec2(0., std::numeric_limits<double>::quiet_NaN())}) {
            (*request.bounds_)[1] = bad;
            Require(!IntersectSurfaceLine(original, request), "reject malformed tensor box");
        }
    }
    if (strict) {
        Require(analytic(raw), "unrefined analytic roof crossings");
    }
    const auto roof     = original.Insert(0, .5);
    const auto inserted = Build(p, roof);
    Require(inserted && inserted.Check(), "knot insertion manifold");
    const BodyQuery q(inserted);
    const auto      crossings = q.FaceLineHits(5, start, 3. * x);
    Require(analytic(crossings), "two isolated roof crossings after knot insertion");
    if (!i) {
        WallQuery                        scan;
        const std::array<std::size_t, 1> roofFace{5};
        scan.faces_ = roofFace;
        Require(!q.ScanWall(scan), "unresolved roof wall scan");
        const auto above   = o + .5 * a * x + .5 * b * y + (h + 1.) * z;
        const auto partial = q.RayKnown(above, -z, 1.e-8);
        Require(
            partial && !partial->second && partial->first.size() == 2 &&
                partial->first.front().face_ == 5 &&
                std::abs(partial->first.front().distance_ - (1. - .25 * d)) < 1.e-12 &&
                q.Ray(above, -z, 1.e-8, 1.)->size() == 1 && q.Ray(above, z, 1.e-8)->empty(),
            "ordered roof crossing");
        const PickRay roofRay{above, -z};
        const auto    pick = q.FireRays(std::span(&roofRay, 1)).front();
        Require(
            pick.status_ == PickStatus::HIT && pick.hit_.face_ == 5 &&
                glm::distance(pick.normal_, z) < 1.e-10,
            "roof selection normal");
        const auto  tangent = q.FaceLineHits(5, start + .0625 * d * z, x);
        const Point peak    = start + .0625 * d * z;
        const auto  nearby  = IntersectSurfaceLine(roof, peak + 1.e-7 * z, x);
        const auto  far     = IntersectSurfaceLine(roof, peak + 2.e-5 * z, x);
        const auto  close   = IntersectSurfaceLine(roof, peak - 1.e-7 * z, x);
        const auto  strict  = IntersectSurfaceLine(roof, peak - 1.e-7 * z, x, 1.e-10);
        Require(
            nearby && nearby->points_.size() == 1 &&
                std::abs(nearby->points_.front().deviation_ - 1.e-7) < 1.e-12 && far &&
                far->points_.empty() && far->intervals_.empty() && close &&
                close->points_.empty() && close->intervals_.size() == 1 && strict &&
                strict->points_.size() == 2 && strict->intervals_.empty(),
            "near tangency and midpoint coincidence tolerance");
        const auto nearest = q.FaceLineHit(5, start + .5 * a * x, x, 1.e-8);
        const auto overlap = q.RayKnown(o + h * z, x, 1.e-8);
        Require(
            tangent && tangent->size() == 1 &&
                std::abs(tangent->front().parameter_ - .5 * a) < 1.e-10,
            "isolated roof tangent");
        Require(
            nearest && glm::distance(*nearest, start + .75 * a * x) < 1.e-10, "forward roof tie");
        const auto common   = IntersectSurfaceLine(roof, o + h * z, x);
        const auto isolated = q.FaceLineHits(5, o + h * z, x);
        Require(
            overlap && overlap->second == 5 && isolated && isolated->empty() && common &&
                common->points_.empty() && common->intervals_.size() == 1 &&
                common->intervals_.front().first.parameter_ == 0. &&
                common->intervals_.front().second.parameter_ == 1. &&
                !q.FaceLineHits(5, o, Point(0.)) && !q.FaceLineHits(6, o, x),
            "coincident and invalid roof lines");
        const auto refined = roof.Insert(0, .25).Insert(1, .5).Insert(0, .75);
        const auto seams   = IntersectSurfaceLine(refined, start, x);
        Require(
            seams && seams->points_.size() == 2 &&
                glm::distance(seams->points_.front().point_, crossings->front().point_) < 1.e-11 &&
                glm::distance(seams->points_.back().point_, crossings->back().point_) < 1.e-11,
            "duplicate knot crossings");
        const auto ball = q.ClosestInBallKnown(above, 2., 1.e-8);
        Require(ball && ball->second == std::vector<std::size_t>{5}, "unknown roof foot");
    }
    const double volume    = a * b * (h + d / 9.);
    const double topMoment = h * h + 2. * h * d / 9. + 4. * d * d / 225.;
    const auto   center    = o + .5 * (a * x + b * y + z * (topMoment / (h + d / 9.)));
    Require(
        std::abs(body.Volume() - volume) < 1e-10 && glm::length(body.Centroid() - center) < 1e-10,
        "analytic moments");
    /*
     * Integrate the height polynomial analytically. Its two mirror symmetries
     * diagonalize inertia in the local x, y, z frame even after rotation.
     */
    const auto xx = a * a * a * b * (h / 12. + d / 180.), yy = a * b * b * b * (h / 12. + d / 180.);
    const auto third  = h * h * h + h * h * d / 3. + 4. * h * d * d / 75. + 4. * d * d * d / 1225.;
    const auto cz     = center.z - o.z;
    const auto zz     = a * b * third / 3. - volume * cz * cz;
    const auto tensor = body.Inertia().value();
    Require(
        glm::length(tensor * x - (yy + zz) * x) < 1e-9 &&
            glm::length(tensor * y - (xx + zz) * y) < 1e-9 &&
            glm::length(tensor * z - (xx + yy) * z) < 1e-9,
        "analytic inertia");
    double area = 0.;
    for (unsigned face = 0; face < 6; ++face) {
        area += body.FaceArea(face).value();
    }
    Require(
        std::abs(area - body.Area()) < 1e-10 &&
            std::abs(body.FaceArea(0).value() - a * b) < 1e-10 &&
            std::abs(body.FaceArea(1).value() - a * h) < 1e-10 && !body.FaceArea(6),
        "face areas");
    const auto bounds = body.Bounds();
    Require(
        bounds && std::abs(bounds->first.z - o.z) < 1e-10 &&
            std::abs(bounds->second.z - (o.z + h + .25 * d)) < 1e-9,
        "interior maximum");
    const auto mesh = body.Triangulate(.01, o);
    Require(std::abs(Audit(body, mesh, .01) - volume) < .011 * a * b, "mesh volume");
    const auto& shell = body.Shell();
    Require(
        shell.geometry_ && shell.vertices_.size() == 8 && shell.edges_.size() == 12 &&
            shell.faces_.size() == 6,
        "source topology");
    if (samples || i % 16 == 0) {
        std::string step;
        Require(SaveGeometry(body, GeometryFormat::STEP, step), "write STEP");
        const auto read = LoadGeometry(step);
        Require(
            read && read.bodies_.size() == 1 && read.bodies_[0].Check() &&
                std::abs(read.bodies_[0].Volume() - volume) < 1e-10,
            "read STEP");
        if (samples) {
            Emit(i, body, step);
        }
        const auto  edited = body.WithSurface(5, Roof(p, -d * z));
        BodyHistory history;
        Require(edited && std::abs(edited.Volume() - a * b * (h - d / 9.)) < 1e-10, "edit");
        Require(
            history.Commit(body) && history.Commit(edited) &&
                !history.Commit(body.WithSurface(5, Roof(p, 4. * a * x))) && history.Undo() &&
                &history.Current().Shell() == &shell && history.Redo() &&
                &history.Current().Shell() == &edited.Shell(),
            "history");
    }
    if (i) {
        return;
    }
    const auto  narrow = original.Insert(0, 0x1p-44);
    BodyHistory protectedHistory;
    Require(
        narrow && protectedHistory.Commit(body) &&
            !protectedHistory.Commit(body.WithSurface(5, narrow)) &&
            &protectedHistory.Current().Shell() == &shell && body.Check(),
        "unsupported endpoint changed the original shell or history");
    Require(
        !Build(p, roof, true) && !Build(p, Roof(p, -9. * h * z)) &&
            !body.WithSurface(5, Roof(p, 4. * a * x)) && !body.WithSurface(0, roof),
        "invalid edit");
    auto shifted = p;
    shifted[4].z += .02;
    Require(!body.WithSurface(5, Roof(shifted, d * z)), "dislocated boundary");
    const auto bad = body.Triangulate(1.e-15, o);
    Require(
        !bad && bad.positions_.empty() && bad.triangles_.empty() && bad.weld_.empty() &&
            bad.triangle_faces_.empty(),
        "partial buffers");
    auto copy      = shell;
    auto g         = std::make_shared<TrimGeometry>(*copy.geometry_);
    copy.geometry_ = g;
    g->maps_.pop_back();
    Require(!copy.Check() && body.Check(), "incomplete maps");
    copy = shell;
    copy.uses_.back().uv_.y += .3;
    Require(!copy.Check() && body.Check(), "changed pcurve");
    Require(
        !body.Bounds(0.) && !Body{}.Bounds() && !shell.TrimPoint(0, -1.) &&
            !shell.EdgePoint(shell.edges_.size(), .5),
        "invalid query");
}

/**
 * @brief Subtracts an analytic through-hole and tests a distant negative extrusion.
 */
void PlateMoments() {
    Region region;
    region.outer_ = {
        {0, 0},
        {4, 0},
        {4, 6},
        {0, 6}
    };
    region.holes_ = {
        {{1, 2}, {3, 2}, {3, 4}, {1, 4}}
    };
    region.frame_.origin_ = {1e8, -2e8, 3e8};
    const auto plate      = Extrude(region, -8.);
    Require(
        plate && plate.FaceArea(0).value() == 20. && plate.FaceArea(1).value() == 20.,
        "perforated cap area");
    const auto  inertia  = plate.Inertia().value();
    const Point expected = (192. * Point{100., 80., 52.} - 32. * Point{68., 68., 8.}) / 12.;
    for (int i = 0; i < 3; ++i) {
        Point row{};
        row[i] = expected[i];
        Require(glm::length(inertia[i] - row) < 1e-9, "plate inertia");
    }
    Require(!Body{}.Inertia() && !Body{}.FaceArea(0), "missing mass properties");
}

/**
 * @brief Rejects open or split links even when two closed shells share only one position.
 */
void Fans() {
    const std::array<glm::uvec3, 4> tetra{
        {{0, 1, 2}, {0, 3, 1}, {1, 3, 2}, {2, 3, 0}}
    };
    using Detail::ClosedTriangleFans;
    Require(
        ClosedTriangleFans(4, tetra) && !ClosedTriangleFans(5, tetra) &&
            !ClosedTriangleFans(4, std::span(tetra).first(3)),
        "tetrahedron fan");
    auto bad = tetra;
    std::swap(bad[2].x, bad[2].y);
    Require(!ClosedTriangleFans(4, bad), "reversed edge");
    bad[2] = {0, 1, 4};
    Require(!ClosedTriangleFans(4, bad), "bad vertex index");
    std::vector<glm::uvec3> shells(tetra.begin(), tetra.end());
    for (const auto t : tetra) {
        shells.push_back(t + 4u);
    }
    Require(!ClosedTriangleFans(8, shells), "separate closed shells");
    for (auto& t : shells) {
        for (int i = 0; i < 3; ++i) {
            if (t[i] == 7) {
                t[i] = 0;
            }
        }
    }
    Require(!ClosedTriangleFans(7, shells), "two fans at one vertex");
}

/**
 * @brief Exercises cross-branch contact, coplanar overlap, tolerance and source labels.
 */
void Contacts() {
    std::vector<Point>      points;
    std::vector<glm::uvec3> triangles;
    for (unsigned i = 0; i < 1024; ++i) {
        const Point p{2. * (i % 32), 2. * (i / 32), 0.};
        points.insert(
            points.end(),
            {
                p, p + Point{1., 0., 0.},
                   p + Point{0., 1., 0.}
        });
        triangles.emplace_back(3 * i, 3 * i + 1, 3 * i + 2);
    }
    const auto offset = points.size();
    points.insert(
        points.end(),
        {
            {.25, .25, -1.},
            {64., .25,  0.},
            {.25, .25,  1.}
    });
    triangles.emplace_back(offset, offset + 1, offset + 2);
    using Detail::SeparatedShell;
    Require(!SeparatedShell(points, triangles, {}, 0.), "cross-branch penetration");
    for (unsigned i = 0; i < 3; ++i) {
        points[offset + i] = points[i] + Point{.125, .125, .001};
    }
    Require(
        SeparatedShell(points, triangles, {}, .0005) &&
            !SeparatedShell(points, triangles, {}, .001),
        "near contact threshold");
    for (unsigned i = 0; i < 3; ++i) {
        points[offset + i].z = 0.;
    }
    std::vector<unsigned> labels(triangles.size());
    Require(
        !SeparatedShell(points, triangles, {}, 0.) && SeparatedShell(points, triangles, labels, 0.),
        "coplanar contact and face labels");
}

/**
 * @brief Checks reversible correspondence and rejects a curve that agrees only at three samples.
 */
void Match() {
    /*
     * Knot insertion and positive rescaling preserve a rational curve, even
     * when the two Bernstein partitions or their parameter directions differ.
     */
    const auto arc     = Curve::Arc({9., -23., 4.}, {3., 0., 0.}, {0., 0., 1.}, 3.5).value();
    const auto refined = arc.Insert(.123456789).value().Insert(.835).value();
    std::vector<glm::dvec4> polygon(refined.Controls().begin(), refined.Controls().end());
    for (auto& point : polygon) {
        point *= 7.5;
    }
    const auto scaled = Curve::Create(refined.Space(), polygon).value();
    for (const auto reverse : {true, false}) {
        const auto other = reverse ? scaled.Reversed() : scaled;
        const auto match = MatchBoundary(arc, other, reverse, 1e-7);
        Require(match && match.gap_ < 1e-7, "homogeneous match");
        for (unsigned i = 0; i <= 1024; ++i) {
            const double t = i / 1024.;
            const auto   s = match.Value(t).value();
            Require(
                glm::distance(arc.Point(t).value(), other.Point(s).value()) <= match.gap_,
                "whole rational interval");
        }
    }
    polygon[1].z += .5;
    const auto damaged = Curve::Create(refined.Space(), polygon).value();
    Require(!MatchBoundary(arc, damaged, false), "rational interior corruption");
    const auto                line  = Curve::Line({0, 0, 0}, {1, 0, 0});
    const auto                basis = Basis::Uniform(3);
    std::array<glm::dvec4, 4> net{
        {{0, 0, 0, 1}, {.2, .01, 0, 1}, {.8, -.01, 0, 1}, {1, 0, 0, 1}}
    };
    const auto impostor = Curve::Create(*basis, net);
    Require(line && impostor && !MatchBoundary(*line, *impostor, false), "interior lift");
    net[1].y = net[2].y = 0.;
    const auto curve    = Curve::Create(*basis, net);
    const auto backward = curve->Reversed();
    const auto map      = MatchBoundary(*line, backward, true);
    Require(
        map && map.nodes_.size() > 2 && !map.Value(-1.) && !map.Inverse(-1.) &&
            map.Inverse(1.) == 0. && map.Inverse(0.) == 1.,
        "reversed map");
    for (unsigned i = 0; i <= 1000; ++i) {
        const auto t = i / 1000.;
        const auto s = map.Value(t);
        Require(
            s && std::abs(map.Inverse(*s).value() - t) < 1e-12 &&
                std::abs(backward.Point(*s)->x - t) <= map.gap_,
            "inverse lift");
    }
}

/**
 * @brief Challenges rotation recognition with displaced poles, folds and multiple turns.
 */
void CheckRevolutions() {
    Require(
        !RevolutionAxis(Body{}) && !PointsRoundAxis({{}, {}}, 1., 2., 12) &&
            !PointsRoundAxis({}, std::numeric_limits<double>::infinity(), 2., 12) &&
            !PointsRoundAxis({}, 0., std::numeric_limits<double>::quiet_NaN(), 1) &&
            PointsRoundAxis({}, 0., 1., 0).value().empty(),
        "ring input validation");
    const auto rim     = Curve::Arc({}, {4., 0., 0.}, {0., 0., 1.}, std::numbers::pi).value();
    const auto section = Basis::Create(2, std::array{0., 0., 0., 1., 1., 1.}).value();
    const auto chart   = [&](std::span<const glm::dvec4> row, const Basis& angle) {
        std::vector<glm::dvec4> controls;
        for (double z : {0., 1., 2.}) {
            for (const auto p : row) {
                controls.push_back(p + glm::dvec4(0., 0., z * p.w, 0.));
            }
        }
        return Surface::Nurbs(angle, section, controls);
    };
    const auto original = chart(rim.Controls(), rim.Space());
    const auto turn     = RecognizeRevolution(original);
    Require(
        turn && turn->turn_.swap_ && !turn->reversed_ && turn->analytic_ &&
            turn->analytic_->kind_ == AxialKind::LINEAR &&
            std::abs(turn->analytic_->radius_ - 4.) < 1e-12 &&
            turn->analytic_->radius_ == turn->analytic_->end_radius_,
        "untagged cylinder");
    Require(
        !RecognizeRevolution(Surface{}) && !RecognizeRevolution(Surface::Plane()),
        "non-tensor rotation");
    const auto& net = std::get<Tensor>(*original.Form());
    for (std::size_t i = 0; i < net.controls_.size(); ++i) {
        auto displaced = net;
        displaced.controls_[i].x += 1e-5;
        Require(!RecognizeRevolution(Surface::Nurbs(std::move(displaced))), "displaced control");
        auto weighted = net;
        weighted.controls_[i] *= 1.00001;
        Require(!RecognizeRevolution(Surface::Nurbs(std::move(weighted))), "coupled weights");
    }
    auto folded = net;
    for (auto& p : std::span(folded.controls_).subspan(5, 5)) {
        p.z = 3. * p.w;
    }
    Require(!RecognizeRevolution(Surface::Nurbs(std::move(folded))), "folded section");
    auto retraced = net;
    for (unsigned i = 0; i < 15; i += 5) {
        retraced.controls_[i + 3] = retraced.controls_[i + 1];
        retraced.controls_[i + 4] = retraced.controls_[i];
    }
    Require(!RecognizeRevolution(Surface::Nurbs(std::move(retraced))), "angular retrace");
    const auto full   = Curve::Arc({}, {4., 0., 0.}, {0., 0., 1.}, 2. * std::numbers::pi).value();
    const auto circle = RecognizeRevolution(chart(full.Controls(), full.Space()));
    Require(
        circle && std::abs(circle->sweep_ - 2. * std::numbers::pi) < 1e-12, "single revolution");
    std::vector<glm::dvec4> extra(full.Controls().begin(), full.Controls().end());
    extra.push_back(extra[1]);
    extra.push_back(extra[2]);
    const auto angle =
        Basis::Create(2, std::array{0., 0., 0., 1., 1., 2., 2., 3., 3., 4., 4., 5., 5., 5.});
    Require(!RecognizeRevolution(chart(extra, angle.value())), "overlapping revolutions");
    Require(RecognizeRevolution(original).has_value(), "immutable rotation source");
}

/**
 * @brief Converts a quadratic quarter parameter into the corresponding polar angle.
 * @param q Coordinate on the rational circle, possibly unwrapped.
 * @return Angle in radians.
 */
double Radians(double q) {
    const auto base = std::floor(q), t = q - base;
    return base * std::numbers::pi * .5 +
           2. * std::atan2(t * std::numbers::sqrt2 * .5, 1. - t + t * std::numbers::sqrt2 * .5);
}

/**
 * @brief Compares analytic positions with homogeneous sweeps including poles and seams.
 */
void CheckRoundForms() {
    Require(!Surface{}.ToNurbs() && !Surface::Plane().ToNurbs(), "unbounded conversion");
    const Point o{10., -3., 7.}, x{1., 3., -2.}, axis{3., -1., 2.};
    for (const auto& form : {
             AxialForm{AxialKind::LINEAR, 5., 5., 8., o, x, axis},
             AxialForm{AxialKind::LINEAR, 5., 0., 8., o, x, axis},
             AxialForm{AxialKind::LINEAR, 5., 2., 8., o, x, axis},
             AxialForm{AxialKind::SPHERE, 5., 0., 0., o, x, axis},
             AxialForm{ AxialKind::TORUS, 5., 2., 0., o, x, axis}
    }) {
        const auto support = Surface::Axial(form);
        const auto patch   = support.ToNurbs();
        Require(
            patch && patch.ToNurbs().Form() == patch.Form() && patch.Domain().period_.x == 4.,
            "round tensor identity");
        for (int i = -16; i <= 80; ++i) {
            for (int j = 0; j <= 32; ++j) {
                const auto u     = i / 16.;
                const auto range = patch.Domain().range_[1].value();
                const auto v     = std::lerp(range.x, range.y, j / 32.);
                const auto b =
                    support.Point(Radians(u), form.kind_ == AxialKind::LINEAR ? v : Radians(v));
                Require(
                    glm::distance(patch.Point(u, v).value(), b.value()) < 1e-11, "round tensor");
            }
        }
    }
    const auto meridian = Curve::Arc(o, {3., 0., 0.}, {0., 1., 0.}, 1.2).value();
    glm::dmat4 place(1.);
    place[1].x = .4;
    place[2].z = 3.;
    place[3]   = glm::dvec4(o, 1.);
    for (bool swap : {false, true}) {
        const auto turn   = Surface::Revolve({meridian, o, axis, place, swap});
        const auto tensor = turn.ToNurbs();
        Require(tensor && tensor.Domain().period_[swap ? 0 : 1] == 4., "turn order");
        for (unsigned i = 0; i <= 128; ++i) {
            const auto q = i / 32., t = i / 128.;
            const auto p = swap ? turn.Point(Radians(q), t) : turn.Point(t, Radians(q));
            const auto r = swap ? tensor.Point(q, t) : tensor.Point(t, q);
            Require(glm::distance(p.value(), r.value()) < 1e-11, "placed rotation");
        }
    }
}

/**
 * @brief Verifies fitted trim continuity, analytic pcurves and failed projections.
 */
void CheckTrims() {
    // A needle shorter than one check interval is invisible at all 1,025 stations.
    const auto flat  = Surface::Axial({AxialKind::LINEAR, 4., 4., 3.}).ToNurbs();
    const auto space = Basis::Create(1, std::array{0., 0., .0001, .0002, 1., 1.}).value();
    const std::array<glm::dvec4, 4> spike{
        {{4., 0., 0., 1.}, {5., 0., .0001, 1.}, {4., 0., .0002, 1.}, {4., 0., 1., 1.}}
    };
    const auto needle  = Curve::Create(space, spike).value();
    const auto sampled = SurfaceProjector(flat).Fit(needle, .001);
    Require(sampled && !BoundTrimGap(flat, needle, *sampled, .001), "subsample spike");
    const auto straight = Curve::Line({4., 0., 0.}, {4., 0., 1.}).value();
    const auto exact    = SurfaceProjector(flat).Fit(straight, .001);
    Require(
        exact && BoundTrimGap(flat, straight, *exact, .001) &&
            !BoundTrimGap(flat, straight, *exact, .00001),
        "bounded straight lift");
    const SurfaceProjector          flatProjector(flat);
    const std::array<glm::dvec2, 2> ends{
        {{0., 0.}, {0., 1.00001}}
    };
    const auto pinned = flatProjector.Fit(straight, .001, ends);
    Require(
        pinned && pinned->Point(0.) == ends.front() && pinned->Point(1.) == ends.back() &&
            BoundTrimGap(flat, straight, *pinned, .001) && !flatProjector.Fit(straight, 1e-6, ends),
        "constrained trim");
    const SurfaceProjector cone(Surface::Axial({AxialKind::LINEAR, 3., 0., 4.}));
    const auto             apex = cone.Project({0., 0., 4.}, 1e-12, glm::dvec2(2., 3.));
    const auto             foot = cone.Project({1.9, 0., 2.3}, .6);
    Require(
        apex && apex->x == 2. && apex->y == 4. && foot && std::abs(foot->y - 2.) < 1e-12 &&
            !cone.Project({1.9, 0., 2.3}, .49),
        "cone generator projection");
    const SurfaceProjector cylinder(Surface::Axial({AxialKind::LINEAR, 3., 3., 4.}));
    Require(
        !cylinder.Project({3., 0., 4.5}, .4) && cylinder.Project({3., 0., 4.5}, .5)->y == 4.,
        "bounded projection");
    const auto wall = Surface::Axial({AxialKind::LINEAR, 4., 4., 10.});
    const auto edge =
        Curve::Arc({0., 0., 3.}, {4. * std::cos(.3), -4. * std::sin(.3), 0.}, {0., 0., 1.}, .8)
            .value();
    for (const auto& face : {wall, wall.ToNurbs()}) {
        const SurfaceProjector projector(face);
        const auto             trim = projector.Fit(edge, .002);
        Require(
            trim && trim->Controls().size() == 769 && trim->SampledGap() < .002 &&
                !projector.Fit(edge, 1e-6) && !projector.Fit(edge, -1.) &&
                !projector.Fit(edge, std::numeric_limits<double>::infinity()),
            "trim accuracy");
        const auto spline = trim->ToSpline().value();
        Require(
            !trim->Point(-1.) && !trim->Derivative(2.) && !trim->RecordTolerance(-1.) &&
                !trim->RecordTolerance(2.) && trim->Point(1.)->x > trim->Point(0.)->x,
            "periodic trim limits");
        for (unsigned i = 0; i <= 1024; ++i) {
            const auto t   = i / 1024.;
            const auto uv  = trim->Point(t).value();
            const auto jet = spline.Jet(t).value();
            Require(
                glm::distance(uv, jet[0]) < 1e-12 &&
                    glm::distance(jet[1], trim->Derivative(t).value()) < 1e-10 &&
                    glm::distance(jet[1], spline.Jet(t, true).value()[1]) < 1e-10 &&
                    glm::distance(face.Point(uv.x, uv.y).value(), edge.Point(t).value()) < .002,
                "periodic lift");
        }
    }
    constexpr auto       w = std::numbers::sqrt2 * .5;
    constexpr std::array knots{0., 0., 0., 1., 1., 1.};
    std::array<Point, 3> poles{
        {{1., 0., 1.}, {w, w, w}, {0., 1., 1.}}
    };
    const auto circle = UVSpline::Rational(knots, poles);
    Require(
        circle && glm::distance(circle->Point(.5).value(), glm::dvec2(w)) < 1e-14 &&
            !circle->Point(-.01) && !circle->Jet(std::numeric_limits<double>::quiet_NaN()),
        "rational pcurve");
    poles[1].z = 0.;
    Require(
        !UVSpline::Rational(knots, poles) && !UVSpline::Create(knots, {}) &&
            !SurfaceProjector(Surface{}).Fit(edge, .1) &&
            !SurfaceProjector(Surface::Plane()).Fit(edge, .1),
        "invalid trim");
}

/**
 * @brief Checks stepped walls across the angular cut, including a narrow circular ledge.
 * @param angle Half of the lowered sector angle.
 */
void CheckProfile(double angle) {
    constexpr auto             pi = std::numbers::pi;
    const Point                x{1., 0., 0.}, y{0., 1., 0.}, z{0., 0., 1.};
    const auto                 a = 10. * std::cos(angle), b = 10. * std::sin(angle);
    const std::array<Point, 8> p{
        {{10., 0., 0.},
         {-10., 0., 0.},
         {10., 0., 7.},
         {a, b, 7.},
         {a, -b, 7.},
         {a, b, 20.},
         {a, -b, 20.},
         {-10., 0., 20.}}
    };
    const auto                 wall = Surface::Axial({AxialKind::LINEAR, 10., 10., 20., {}, x, z});
    std::array<TrimmedFace, 6> faces{
        {{Surface::Plane({{}, x, y}), true, {1, 0}, {}, {1, 2}},
         {wall, false, {0, 1, 7, 5, 3, 2}, {}, {1, 0, 0, 0, 0, 0}},
         {wall, false, {1, 0, 2, 4, 6, 7}, {}, {2, 0, 0, 0, 0, 0}},
         {Surface::Plane({20. * z, x, y}), false, {5, 7, 6}, {}, {}},
         {Surface::Plane({7. * z, x, y}), false, {4, 2, 3}, {}, {}},
         {Surface::Plane({a * x, y, z}), false, {3, 5, 6, 4}, {}, {}}}
    };
    const auto arc = [&](unsigned i, unsigned j, double sweep, unsigned id = 0) {
        const auto center = p[i].z * z;
        return CurveEdge{
            {i, j},
            Curve::Arc(center, p[i] - center, z, sweep).value(), id
        };
    };
    std::array curves{
        arc(0, 1, pi, 1),
        arc(1, 0, pi, 2),
        arc(2, 3, angle),
        arc(4, 2, angle),
        arc(5, 7, pi - angle),
        arc(7, 6, pi - angle)};
    const auto body = Body::FromPatches(p, faces, curves);
    Require(
        body && body.Check() && body.Counts().faces_ == 6 && body.Counts().edges_ == 12 &&
            !RevolutionAxis(body),
        "stepped cylinder");
    const auto volume = 2000. * pi - 13. * (100. * angle - a * b);
    const auto area   = 600. * pi + 26. * (b - 10. * angle);
    Require(
        std::abs(body.Volume() - volume) < 1e-9 && std::abs(body.Area() - area) < 1e-9,
        "step integrals");
    for (const auto tolerance : {.125, .01, .002}) {
        const auto packed = Audit(body, body.Triangulate(tolerance), tolerance);
        Require(std::abs(packed - volume) < area * tolerance, "step volume");
    }
    std::string bytes;
    Require(SaveGeometry(body, GeometryFormat::STEP, bytes), "step export");
    const auto copy = LoadGeometry(bytes);
    Require(
        copy && copy.bodies_.size() == 1 && copy.bodies_[0].Check() &&
            std::abs(copy.bodies_[0].Volume() - volume) < 1e-8,
        "step reimport");
    curves[2] = arc(2, 3, angle - 2. * pi);
    Require(!Body::FromPatches(p, faces, curves) && body.Check(), "backtracking step");
}

/**
 * @brief Exercises partial turns against independent integrals of circular segments.
 * @param i Variation of slope, height, angular opening, loop start and placement.
 */
void CheckPartialTurn(unsigned i) {
    const double                    a      = 2. + (i % 13) * .24;
    const double                    b      = i % 3 == 0 ? a : 1.5 + (i % 11) * .37;
    const double                    height = 3. + (i % 17) * .35;
    const double                    sweep  = (35. + (i * 79 % 310)) * (std::numbers::pi / 180.);
    const auto                      normal = glm::normalize(Point{1. + i % 5, -2. + i % 7, 5.});
    const auto                      x      = glm::normalize(glm::cross(Point{0., 1., 0.}, normal));
    const auto                      y      = glm::cross(normal, x);
    const auto                      end    = std::cos(sweep) * x + std::sin(sweep) * y;
    const Point                     origin{1. + i % 13, -3., 7.};
    const auto                      top = origin + height * normal;
    const std::array                p{origin + a * x, origin + a * end, top + b * end, top + b * x};
    const std::array<glm::dvec4, 4> control{
        glm::dvec4(p[0], 1.), glm::dvec4(p[3], 1.), glm::dvec4(p[1], 1.), glm::dvec4(p[2], 1.)};
    const auto linear  = Basis::Uniform(1).value();
    const auto support = Surface::Axial({AxialKind::LINEAR, a, b, height, origin, y, normal});
    const auto ruled   = Surface::Nurbs(linear, linear, control);
    std::array<TrimmedFace, 4> faces{
        {{support, false, {0, 1, 2, 3}, {}, {1, 2, 3, 4}},
         {Surface::Plane({origin, x, y}), true, {1, 0}, {}, {1, 5}},
         {Surface::Plane({top, x, y}), false, {3, 2}, {}, {3, 6}},
         {ruled, false, {0, 3, 2, 1}, {}, {4, 6, 2, 5}}}
    };
    const auto shift = i % 4;
    std::rotate(faces[0].outer_.begin(), faces[0].outer_.begin() + shift, faces[0].outer_.end());
    auto& ids = faces[0].edge_ids_;
    std::rotate(ids.begin(), ids.begin() + shift, ids.end());
    const std::array<CurveEdge, 2> curves{
        {{{0, 1}, Curve::Arc(origin, a * x, normal, sweep).value(), 1},
         {{2, 3}, Curve::Arc(top, b * end, normal, -sweep).value(), 3}}
    };
    const auto body = Body::FromPatches(p, faces, curves);
    Require(!RevolutionAxis(body), "partial wall is not a complete revolution");
    Require(body && body.Check() && body.Counts().faces_ == 4, "trimmed axial shell");
    const auto sector = .5 * (sweep - std::sin(sweep));
    const auto volume = sector * height * (a * a + a * b + b * b) / 3.;
    const auto wall   = .5 * sweep * (a + b) * std::hypot(height, b - a);
    const auto cut =
        (a + b) * std::sin(.5 * sweep) * std::hypot(height, (b - a) * std::cos(.5 * sweep));
    const auto area = wall + cut + sector * (a * a + b * b);
    Require(
        std::abs(body.Volume() - volume) < 1e-9 && std::abs(body.Area() - area) < 1e-9 &&
            std::abs(body.FaceArea(0).value() - wall) < 1e-9,
        "partial turn integrals");
    Require(body.ExactCylinderFace(0).has_value() == (a == b), "partial turn support");
    const auto mesh   = body.Triangulate(.02, origin);
    const auto packed = Audit(body, mesh, .02);
    Require(std::abs(packed - volume) < .02 * area, "partial turn mesh");
    std::string bytes;
    Require(SaveGeometry(body, GeometryFormat::STEP, bytes), "partial turn write");
    const auto copy = LoadGeometry(bytes);
    Require(
        copy && copy.bodies_.size() == 1 && copy.bodies_[0].Check() &&
            std::abs(copy.bodies_[0].Volume() - volume) < 1e-8 &&
            std::abs(copy.bodies_[0].Area() - area) < 1e-8,
        "partial turn round trip");
    if (i == 0) {
        auto damaged = curves;
        auto row     = std::vector<glm::dvec4>(
            curves[0].curve_.Controls().begin(), curves[0].curve_.Controls().end());
        row[1] += glm::dvec4(.01 * x, 0.);
        damaged[0].curve_ = Curve::Create(curves[0].curve_.Space(), row).value();
        Require(!Body::FromPatches(p, faces, damaged), "off-cone arc interior");
        faces[0].reversed_ = true;
        Require(!Body::FromPatches(p, faces, curves), "reverse wall normal");
    }
}

/**
 * @brief Shares one analytic biquadratic support with the external SolidCore test.
 * @param mode Emit STEP or read lines to report points or coincident endpoints.
 * @return Zero after all input records have been processed.
 */
int TensorLines(std::string_view mode) {
    const std::array<Point, 8> p{
        Point{0, 0, 0},
        Point{4, 0, 0},
        Point{4, 3, 0},
        Point{0, 3, 0},
        Point{0, 0, 2},
        Point{4, 0, 2},
        Point{4, 3, 2},
        Point{0, 3, 2}
    };
    const auto body = Build(p, Roof(p, {0., 0., 2.}));
    Require(body && body.Check(), "tensor line fixture");
    if (mode == "--line-step") {
        std::string step;
        Require(bool(SaveGeometry(body, GeometryFormat::STEP, step)), "tensor line STEP");
        std::cout << step;
        return 0;
    }
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout << std::setprecision(17);
    const BodyQuery query(body);
    if (mode == "--point-local") {
        const auto              surface = query.FaceSurface(5);
        Detail::TensorEvaluator patch(*surface.ControlNet());
        unsigned                id;
        Point                   origin;
        glm::dvec2              seed, low, high;
        while (std::cin >> id >> origin.x >> origin.y >> origin.z >> seed.x >> seed.y >> low.x >>
               low.y >> high.x >> high.y) {
            const auto hit = Detail::MinimizePoint(patch, origin, seed, low, high, false);
            std::cout << id;
            if (hit) {
                std::cout << ' ' << hit->uv_.x << ' ' << hit->uv_.y << ' ' << hit->distance_;
            }
            std::cout << '\n';
        }
        return 0;
    }
    if (mode == "--line-local" || mode == "--line-projected") {
        const bool              projected = mode == "--line-projected";
        const auto              surface   = query.FaceSurface(5);
        Detail::TensorEvaluator patch(*surface.ControlNet());
        unsigned                id;
        Point                   origin, d, seed;
        while (std::cin >> id >> origin.x >> origin.y >> origin.z >> d.x >> d.y >> d.z >> seed.x >>
               seed.y >> seed.z) {
            const Point low(projected ? -15.37 : -16., 0., 0.),
                high(projected ? 16.125 : 16., 1., 1.);
            const Detail::LineSolve solver{patch, origin, d, low, high, 1.e-5};
            const auto              hit = projected ? solver.Intersect() : solver.From(seed);
            std::cout << id;
            if (hit) {
                std::cout << ' ' << hit->parameter_ << ' ' << hit->uv_.x << ' ' << hit->uv_.y << ' '
                          << hit->deviation_;
            }
            std::cout << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }
    unsigned id;
    Point    o, d;
    while (std::cin >> id >> o.x >> o.y >> o.z >> d.x >> d.y >> d.z) {
        const auto before = std::chrono::steady_clock::now();
        const auto hits   = [&]() -> std::optional<std::vector<LineHit>> {
            if (mode == "--line-trial") {
                return query.FaceLineHits(5, o, d);
            }
            const auto solutions = IntersectSurfaceLine(query.FaceSurface(5), o, d);
            if (!solutions) {
                return {};
            }
            std::vector<LineHit> endpoints;
            for (const auto& [first, last] : solutions->intervals_) {
                endpoints.push_back(first);
                endpoints.push_back(last);
            }
            return endpoints;
        }();
        const auto duration = std::chrono::steady_clock::now() - before;
        std::cout << id << ' '
                  << std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count() << ' '
                  << (hits ? int(hits->size()) : -1);
        if (hits) {
            for (const auto& h : *hits) {
                std::cout << ' ' << h.parameter_ << ' ' << h.point_.x << ' ' << h.point_.y << ' '
                          << h.point_.z << ' ' << h.uv_.x << ' ' << h.uv_.y;
            }
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
}

/**
 * @brief Runs the deterministic tensor-solid smoke test.
 * @param argc Argument count including the program name.
 * @param argv Optional fixture output modes or --line-trial for signed surface intersections.
 * @return Nonzero for an invariant violation.
 */
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--strict-elevation") {
            CheckShortSpans(true);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--strict-curve") {
            CheckCurveMetrics(true);
            return 0;
        }
        const bool byValue = argc == 2 && std::string_view(argv[1]) == "--bounded-values";
        if (byValue || (argc == 2 && std::string_view(argv[1]) == "--bounded-lines")) {
            return LineTests::Bounded([byValue](const auto& poles) {
                const auto                basis = Basis::Uniform(2).value();
                std::array<glm::dvec4, 9> controls;
                for (std::size_t i = 0; i < 9; ++i) {
                    const auto& p = poles[i];
                    controls[i]   = {p[0], p[1], p[2], 1.};
                }
                const auto s = Surface::Nurbs(basis, basis, controls);
                return [s, byValue, result = LineIntersections{}](
                           const auto& q, auto& hits) mutable {
                    SurfaceLineQuery request;
                    request.through_   = {q[0], q[1], q[2]};
                    request.direction_ = {q[3], q[4], q[5]};
                    request.bounds_    = std::array{glm::dvec2(q[6], q[8]), glm::dvec2(q[7], q[9])};
                    if (q[10] < q[11]) {
                        request.interval_ = glm::dvec2(q[10], q[11]);
                    }
                    request.ray_ = q[12] != 0.;
                    if (byValue) {
                        auto value = IntersectSurfaceLine(s, request);
                        if (!value) {
                            return false;
                        }
                        result = std::move(*value);
                    } else if (!IntersectSurfaceLine(s, request, result)) {
                        return false;
                    }
                    const auto emit = [&](double kind, const LineHit& h) {
                        hits.push_back(
                            {kind,
                             h.parameter_,
                             h.point_.x,
                             h.point_.y,
                             h.point_.z,
                             h.uv_.x,
                             h.uv_.y});
                    };
                    for (const auto& h : result.points_) {
                        emit(0., h);
                    }
                    for (const auto& [first, last] : result.intervals_) {
                        emit(1., first);
                        emit(2., last);
                    }
                    return true;
                };
            });
        }
        const std::string_view mode  = argc == 2 ? argv[1] : "";
        const int              fixed = mode == "--iso-u" ? 0 : mode == "--iso-v" ? 1 : -1;
        if (fixed >= 0 || mode == "--line-jets") {
            return LineTests::Jets(
                [fixed](unsigned p, unsigned q, const auto& a, const auto& b, const auto& poles) {
                    const auto              width = a.size() - p - 1, height = b.size() - q - 1;
                    std::vector<glm::dvec4> net(poles.size());
                    for (unsigned i = 0; i < width; ++i) {
                        for (unsigned j = 0; j < height; ++j) {
                            const auto& [x, y, z, w] = poles[i * height + j];
                            net[j * width + i]       = {x, y, z, w};
                        }
                    }
                    auto surface = Surface::Nurbs(*Basis::Create(p, a), *Basis::Create(q, b), net);
                    Require(surface.ControlNet() != nullptr, "line jet tensor");
                    return [surface,
                            fixed,
                            evaluator = Detail::TensorEvaluator(*surface.ControlNet())](
                               double u, double v, bool second) mutable {
                        if (fixed >= 0) {
                            const auto jet = evaluator.IsoJet(fixed, {u, v});
                            Require(jet.has_value() && !second, "isoparametric jet evaluation");
                            return std::array<Point, 6>{(*jet)[0], (*jet)[1], (*jet)[2]};
                        }
                        const auto jet = surface.Jet(u, v, second ? 2 : 1);
                        Require(bool(jet), "line jet evaluation");
                        return std::array{
                            jet->point_, jet->du_, jet->dv_, jet->duu_, jet->duv_, jet->dvv_};
                    };
                });
        }
        if (argc == 2 && (std::string_view(argv[1]) == "--line-step" ||
                          std::string_view(argv[1]) == "--line-local" ||
                          std::string_view(argv[1]) == "--line-projected" ||
                          std::string_view(argv[1]) == "--point-local" ||
                          std::string_view(argv[1]) == "--line-trial" ||
                          std::string_view(argv[1]) == "--line-ranges")) {
            return TensorLines(argv[1]);
        }
        if (argc == 2 && std::string_view(argv[1]) == "--roof-lines") {
            std::cout << std::setprecision(17);
            for (unsigned i = 0; i < 1024; ++i) {
                Trial(i, false, true);
            }
            return 0;
        }
        const bool samples     = argc == 2 && std::string_view(argv[1]) == "--samples";
        const bool strictShape = argc == 2 && std::string_view(argv[1]) == "--strict-shape";
        const bool cylinders   = argc == 2 && std::string_view(argv[1]) == "--cylinders";
        const bool tubes       = argc == 2 && std::string_view(argv[1]) == "--tubes";
        const bool frustums    = argc == 2 && std::string_view(argv[1]) == "--frustums";
        Require(
            argc == 1 || samples || cylinders || tubes || frustums || strictShape,
            "expected --samples, --strict-shape, --cylinders, --tubes, --frustums or no arguments");
        std::cout << std::setprecision(17);
        SurfaceLines();
        PlateMoments();
        Contacts();
        Fans();
        Match();
        CheckSeams();
        CheckRevolutions();
        CheckTurnedParts();
        CheckExtrusions();
        CheckSplits();
        CheckEdgePicks();
        CheckBlends();
        CheckOffsets();
        CheckHelix();
        CheckMaterial();
        CheckBooleans();
        CheckLofts();
        CheckPaths();
        CheckFaceSupport();
        CheckBodyQuery();
        CheckWallScan();
        CheckSelection();
        CheckIndexedTrims();
        CheckNeutralSheets();
        CheckDevelopedSplines();
        CheckAffine();
        CheckInterpolation();
        CheckEndFits();
        CheckProfile();
        CheckSketchArcs();
        CheckSketchSections();
        CheckSketchPlacement();
        CheckEllipseDistance();
        CheckRimGaps();
        CheckRimLimits();
        CheckSplineEditing();
        CheckKnotRemoval();
        CheckEndSpans();
        CheckTensorReduction();
        CheckTensorKnotRemoval();
        CheckShortSpans(false);
        CheckTensorElevation();
        CheckReduction();
        CheckSplineJoins();
        CheckRebuild();
        CheckSpanExtraction();
        CheckLinearExtents();
        CheckSections();
        CheckCurveMetrics(false);
        CheckPlanarFit();
        CheckDatums();
        if (argc == 1) {
            CheckToolFrames();
        }
        CheckSolidMotion();
        CheckPointPaths();
        CheckRoundForms();
        CheckTrims();
        CheckProfile(.04);
        CheckProfile(1.35);
        for (unsigned i = 0; i < 1024; ++i) {
            try {
                if (argc == 1) {
                    CheckPartialTurn(i);
                }
                if (argc == 1 || samples || strictShape) {
                    Trial(i, samples, false, strictShape);
                }
                if (argc == 1 || cylinders) {
                    CheckCylinder(i, cylinders, false);
                }
                if (argc == 1 || frustums) {
                    CheckFrustum(i, frustums);
                }
                if (argc == 1 || tubes) {
                    CheckCylinder(i, tubes, true);
                }
            } catch (const std::exception&) {
                std::cerr << "case " << i << ' ';
                throw;
            }
        }
        if (argc == 1) {
            std::cout << "SMLib roof replay reproduced 126 analytic misses on 1024 original nets. "
                         "All 1024 midpoint knot tests passed.\n";
            std::cout << "1024 partial turns, 1024 tensor solids, 1024 cylinders, 1024 frustums, "
                         "1024 tubes, analytic "
                         "moments and "
                         "inertia, welded "
                         "fans, STEP and "
                         "history passed\n";
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
