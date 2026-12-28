/** @file curves.cc
 * @brief Preserve exact spline curves and trim at native parameter values.
 */
#include "exact.h"
#include "circular.h"
#include "solid/curve/recognition.h"
#include "solid/construct/extrude.h"
#include "solid/construct/region.h"
#include "solid/construct/patch.h"
#include "solid/tessellation/planar-mesh.h"
#include "bridge-handles.h"
#include "solid/curve/crossings.h"
#include "solid/curve/fit.h"
#include "solid/curve/join.h"
#include "solid/split/split.h"
#include "solid/curve/measure.h"
#include "solid/nurbs/interpolate.h"
#include <algorithm>
#include <numbers>

namespace XOS::Sr3d::Detail {
namespace {
using T     = SurfaceTool;
using P     = glm::dvec3;
using Curve = CAD::Curve;

std::optional<Curve> Span(std::vector<glm::dvec4> points, unsigned degree) {
    auto basis = CAD::Basis::Uniform(degree, points.size());
    if (!basis) {
        return {};
    }
    return Curve::FromEuclidean(std::move(*basis), std::move(points));
}

// A uniform periodic cubic uses three wrapped controls. Interpolation requires
// P[i-1] + 4P[i] + P[i+1] = 6Q[i]. Jacobi contracts the error by at least
// one half per pass regardless of path size. Solve in the local plane.
std::optional<Curve>
Periodic(const SketchPlane& plane, std::span<const glm::dvec3> path, bool through) {
    const size_t n = path.size();
    if (n < 3 || glm::distance(path.front(), path.back()) < 1e-7) {
        return {};
    }
    std::vector<glm::dvec3> p(path.begin(), path.end());
    if (through) {
        auto next = p;
        for (int pass = 0; pass < 54; ++pass) {
            for (size_t i = 0; i < n; ++i) {
                next[i] = (6. * path[i] - p[(i + n - 1) % n] - p[(i + 1) % n]) * .25;
            }
            p.swap(next);
        }
    }
    std::vector<double> knots(n + 7);
    for (size_t i = 0; i < knots.size(); ++i) {
        knots[i] = (double(i) - 3.) / n;
    }
    auto basis = CAD::Basis::Adopt(3, std::move(knots));
    if (!basis) {
        return {};
    }
    std::vector<glm::dvec4> poles;
    for (size_t i = 0; i < n + 3; ++i) {
        poles.emplace_back(plane.Point3(p[(i + n - 1) % n]), 1.);
    }
    // FromEuclidean requires clamped endpoints. These unit weights are already homogeneous.
    return Curve::Adopt(std::move(*basis), std::move(poles));
}

// Only fold aliases for this specific periodic basis, never for a clamped
// NURBS with independently editable coincident poles.
size_t WrappedPoles(const Curve& curve) {
    auto p = curve.Controls();
    auto k = curve.Space().Knots();
    if (curve.Space().Degree() != 3 || p.size() < 6) {
        return 0;
    }
    for (size_t i = 0; i < 3; ++i) {
        if (p[i] != p[p.size() - 3 + i]) {
            return 0;
        }
    }
    for (size_t i = 0; i < k.size(); ++i) {
        if (k[i] != (double(i) - 3.) / (p.size() - 3)) {
            return 0;
        }
    }
    return 3;
}

// Only split at full-multiplicity internal knots. Smooth spline spans stay together.
std::vector<double> ChainBreaks(const Curve& curve) {
    std::vector<double> cuts;
    const auto& space = curve.Space();
    const auto knots = space.Knots();
    const auto d = space.Degree();
    if (!d || !space.IsClamped()) return cuts;
    for (size_t i = d + 1; i < space.Count();) {
        size_t j = i + 1;
        while (j < space.Count() && knots[j] == knots[i]) ++j;
        if (j - i == d) cuts.push_back(knots[i]);
        i = j;
    }
    return cuts;
}

// Grow from the first selected curve, preserving its direction even for unordered selections.
bool JoinChain(ExactGeometry& model, const std::vector<uint32_t>& ids) {
    if (ids.size() < 2 || ids.size() > 1024) return false;
    constexpr double tolerance = 1.e-7;
    auto& curves = model.curves_;
    auto& normals = model.curve_normals_;
    std::vector<std::array<P, 2>> ends;
    std::vector<bool> used(curves.size());
    for (auto id : ids) {
        if (id >= curves.size() || used[id] || !curves[id].Space().IsClamped()) return false;
        used[id] = true;
        const auto poles = curves[id].Controls();
        auto a = poles.front(), b = poles.back();
        if (!(a.w > 0. && b.w > 0.)) return false;
        ends.push_back({P(a) / a.w, P(b) / b.w});
        if (glm::distance(ends.back()[0], ends.back()[1]) <= tolerance) return false;
    }
    // Reject ambiguous junctions before trying any ordering.
    std::vector<int> mate(ids.size() * 2, -1);
    for (int i = 0; i < int(mate.size()); ++i) {
        for (int j = 0; j < i; ++j) {
            if (glm::distance(ends[i / 2][i % 2], ends[j / 2][j % 2]) > tolerance) continue;
            if (mate[i] >= 0 || mate[j] >= 0) return false;
            mate[i] = j;
            mate[j] = i;
        }
    }
    auto merged = curves[ids.front()];
    std::vector<bool> seen(ids.size());
    seen[0] = true;
    size_t count = 1;
    for (int end : {1, 0}) {
        while (mate[end] >= 0) {
            const int next = mate[end] / 2;
            if (seen[next]) break;
            auto result = CAD::JoinCurves(merged, curves[ids[next]], tolerance);
            if (!result) return false;
            merged = std::move(*result);
            seen[next] = true;
            ++count;
            end = mate[end] ^ 1;
        }
    }
    if (count != ids.size()) return false;
    const auto first = std::ranges::min(ids);
    normals.resize(curves.size(), P(0.));
    normals[first] = normals[ids.front()];
    curves[first] = std::move(merged);
    used[first] = false;
    size_t out = first + 1;
    for (size_t i = out; i < curves.size(); ++i) {
        if (used[i]) continue;
        if (out != i) {
            curves[out] = std::move(curves[i]);
            normals[out] = normals[i];
        }
        ++out;
    }
    curves.erase(curves.begin() + out, curves.end());
    normals.resize(out);
    return true;
}

bool JoinedLine(const Curve& curve) {
    auto p = curve.Controls();
    return curve.Space().Degree() == 1 && p.size() >= 4 && p.front() == p.back();
}

// Closed clamped splines share an endpoint, including after degree elevation.
// Moving the seam must update both copies without changing the rational weights.
bool JoinedSpline(const Curve& curve) {
    auto p = curve.Controls();
    return curve.Space().Degree() >= 2 && curve.Space().IsClamped() && p.size() >= 4 &&
           p.front() == p.back();
}

// The kernel gives us a pair of outward loops, including new boundary
// vertices shared with adjacent faces. Replace only their common seam.
// The two uses must traverse exactly the same corners in reverse order.
bool ShapeSeam(CAD::Body& body, size_t seam, const SketchPlane& plane,
               const SurfaceOperation& op, const std::optional<Curve>& spline) {
    const auto& shell = body.Shell();
    // Rebuilding planar rings must never flatten an existing curved trim.
    for (size_t i = 0; i < body.Counts().edges_; ++i) {
        auto edge = body.EdgeCurve(i);
        if (!edge || edge->Kind() != CAD::EdgeKind::LINE) return false;
    }
    auto points = shell.vertices_;
    const auto ends = body.EdgeVertices(seam);
    if (!ends) return false;
    auto first = ends->x, last = ends->y;
    const auto start = plane.Point(op.path_.front());
    if (glm::distance(points[first], start) > glm::distance(points[last], start))
        std::swap(first, last);
    const uint32_t begin = points.size();
    if (!spline) {
        for (size_t i = 1; i + 1 < op.path_.size(); ++i) {
            if (!(glm::length(op.path_[i]) <= 1.e6)) return false;
            points.push_back(plane.Point(op.path_[i]));
        }
    }
    std::vector<CAD::PlanarFace> faces;
    std::vector<CAD::TrimmedFace> patches;
    unsigned uses = 0;
    for (size_t i = 0; i < shell.faces_.size(); ++i) {
        auto& face = faces.emplace_back();
        for (const auto& loop : body.FaceLoops(i)) {
            auto& ring = face.outer_.empty() ? face.outer_ : face.holes_.emplace_back();
            for (uint32_t j = 0; j < loop.size_; ++j) {
                const auto& use = shell.uses_[loop.first_ + j];
                ring.push_back(use.vertex_);
                if (use.edge_ != seam) continue;
                ++uses;
                if (use.vertex_ == first) {
                    for (uint32_t v = begin; v < points.size(); ++v) ring.push_back(v);
                } else {
                    for (uint32_t v = points.size(); v > begin; --v) ring.push_back(v - 1);
                }
            }
        }
        if (spline) {
            auto& patch = patches.emplace_back();
            patch.surface_ = CAD::Surface::Plane(shell.faces_[i].plane_);
            patch.outer_ = std::move(face.outer_);
            patch.holes_ = std::move(face.holes_);
        }
    }
    if (uses != 2) return false;
    auto result = spline ? CAD::Body::FromPatches(points, patches,
                               std::array{CAD::CurveEdge{{first, last}, *spline}})
                         : CAD::Body::FromFaces(points, faces);
    if (!result || !result.Shell().IsClosedManifold() ||
        result.Counts().faces_ != body.Counts().faces_ ||
        !(std::abs(result.Volume() - body.Volume()) < body.Volume() * 1.e-9) ||
        !(std::abs(result.Area() - body.Area()) < body.Area() * 1.e-9)) return false;
    body = std::move(result);
    return true;
}

// Solid extends the cutting plane beyond the two picked points. Accept its
// result only if it created exactly the requested bounded edge on this face.
bool Knife(
    CAD::Body&         body,
    size_t             face,
    const SketchPlane& plane,
    const SurfaceOperation& op,
    const std::optional<Curve>& spline) {
    const auto start = op.path_.front(), end = op.path_.back();
    if (!(glm::length(start) <= 1.e6 && glm::length(end) <= 1.e6 &&
          glm::distance(start, end) > 1.e-5)) {
        return false;
    }
    auto a = plane.Point(start), b = plane.Point(end);
    auto split = CAD::SplitAllFaces(
        body, std::array{face}, CAD::PlaneForm{a, glm::normalize(b - a), plane.normal_});
    if (!split || split->result_.added_ != std::vector<size_t>{1}) {
        return false;
    }
    auto& output  = split->result_.body_;
    std::optional<size_t> seam;
    for (size_t i = 0; i < split->edges_.size(); ++i) {
        if (split->edges_[i]) {
            continue;
        }
        auto x = output.Shell().EdgePoint(i, 0.), y = output.Shell().EdgePoint(i, 1.);
        if (!x || !y) {
            return false;
        }
        auto same = [](P p, P q) { return glm::distance(p, q) <= 1.e-6; };
        if (!((same(a, *x) && same(b, *y)) || (same(a, *y) && same(b, *x)))) {
            return false;
        }
        if (seam) return false;
        seam = i;
    }
    if (!seam || (op.path_.size() > 2 && !ShapeSeam(output, *seam, plane, op, spline))) {
        return false;
    }
    body = std::move(output);
    return true;
}

// Both preview and commit use the same kernel fit and the same support plane.
// One span per pair of clicks with simple interior knots. Zero endpoint
// acceleration avoids the long extrapolated handles of a not-a-knot fit.
// Centripetal spacing damps overshoot when a long mouse move follows a short span.
std::optional<Curve> NaturalSpline(const SketchPlane& plane, std::span<const glm::dvec3> path) {
    const size_t n = path.size();
    if (n == 2) {
        return Curve::LineChecked(plane.Point3(path[0]), plane.Point3(path[1]));
    }
    std::vector<double> t(n);
    for (size_t i = 1; i < n; ++i) {
        t[i] = t[i - 1] + std::sqrt(glm::distance(path[i], path[i - 1]));
    }
    const double total = t.back();
    for (auto& u : t) {
        u /= total;
    }
    std::vector<double> knots(3, 0.);
    knots.insert(knots.end(), t.begin(), t.end());
    knots.insert(knots.end(), 3, 1.);
    auto basis = CAD::Basis::Create(3, knots);
    if (!basis) {
        return {};
    }

    // Solve for the n interior poles. The first and last rows are the
    // natural boundary conditions, all others interpolate the clicked points.
    std::vector<double>     upper(n);
    std::vector<glm::dvec3> rhs(n);
    for (size_t i = 0; i < n; ++i) {
        auto row = basis->Evaluate(t[i], i == 0 || i + 1 == n ? 2 : 0);
        if (!row) {
            return {};
        }
        auto coeff = [&](size_t j) {
            if (j < row->first_ || j > row->first_ + 3) {
                return 0.;
            }
            return row->rows_[i == 0 || i + 1 == n ? 2 : 0][j - row->first_];
        };
        double left = coeff(i), diag = coeff(i + 1), right = coeff(i + 2);
        auto   target = path[i];
        if (i == 0) {
            target = -left * path.front();
        }
        if (i + 1 == n) {
            target = -right * path.back();
        }
        if (i) {
            diag -= left * upper[i - 1];
            target -= left * rhs[i - 1];
        }
        if (!(std::abs(diag) > 1.e-14)) {
            return {};
        }
        upper[i] = right / diag;
        rhs[i]   = target / diag;
    }
    for (size_t i = n - 1; i > 0; --i) {
        rhs[i - 1] -= upper[i - 1] * rhs[i];
    }
    std::vector<glm::dvec4> poles;
    poles.emplace_back(plane.Point3(path.front()), 1.);
    for (auto p : rhs) {
        poles.emplace_back(plane.Point3(p), 1.);
    }
    poles.emplace_back(plane.Point3(path.back()), 1.);
    return Curve::Adopt(std::move(*basis), std::move(poles));
}

std::optional<Curve>
FitSpline(const SketchPlane& plane, std::span<const glm::dvec3> path, SplineMode mode) {
    if (path.size() < 2 || path.size() > 4096 ||
        (mode != SplineMode::THROUGH && mode != SplineMode::NATURAL &&
         mode != SplineMode::CENTRIPETAL && mode != SplineMode::CONTROL && !ClosedSpline(mode))) {
        return {};
    }
    const unsigned degree = std::min<size_t>(3, path.size() - 1);
    std::vector<P> points;
    points.reserve(path.size());
    for (size_t i = 0; i < path.size(); ++i) {
        if (!(glm::length(path[i]) <= 1.e6) || (i && glm::distance(path[i - 1], path[i]) < 1.e-7)) {
            return {};
        }
        points.push_back(plane.Point3(path[i]));
    }
    if (ClosedSpline(mode)) {
        return Periodic(plane, path, mode == SplineMode::CLOSED_THROUGH);
    }
    // A single quadratic/cubic span is enough for up to four clicks.
    // Longer strokes keep the natural ends to bound the final handle as the
    // cursor travels far beyond the previous chord.
    if (mode == SplineMode::NATURAL || (mode == SplineMode::CENTRIPETAL && path.size() > 4)) {
        return NaturalSpline(plane, path);
    }
    if (mode == SplineMode::CENTRIPETAL) {
        return CAD::InterpolateCurve(points, degree, CAD::Parameterization::CENTRIPETAL);
    }
    if (mode == SplineMode::THROUGH) {
        return CAD::InterpolateCurve(points, degree);
    }
    std::vector<glm::dvec4> poles;
    poles.reserve(path.size());
    for (const auto& p : points) {
        poles.emplace_back(p, 1.);
    }
    return Span(std::move(poles), degree);
}

// One-sided arc length derivatives decouple the shape from the source knot spacing.
// Both ends are constructed looking inward, so end B needs no second reversal.
using Jet = std::array<P, 4>;

std::optional<Jet> InwardJet(const Curve& curve, const BridgeEnd& end) {
    const auto domain = curve.Space().Range();
    const auto u      = std::lerp(domain.x, domain.y, end.parameter_);
    const bool left   = u == domain.y || (u != domain.x && end.forward_);
    auto       data   = curve.Jet(u, end.order_, left);
    if (!data) {
        return {};
    }
    Jet result{};
    result[0] = (*data)[0];
    if (!end.order_) {
        return result;
    }
    const auto v     = (*data)[1];
    double     speed = glm::length(v);
    if (!(speed > 1.e-12)) {
        return {};
    }
    const auto tangent = v / speed;
    const auto sign    = end.forward_ ? 1. : -1.;
    result[1]          = sign * tangent;
    if (end.order_ >= 2) {
        const auto   a         = (*data)[2];
        const double ds        = glm::dot(tangent, a);
        const auto   curvature = (a - tangent * ds) / (speed * speed);
        result[2]              = curvature;
        if (end.order_ == 3) {
            const auto jerk = (*data)[3];
            result[3] =
                sign *
                ((jerk - tangent * glm::dot(tangent, jerk)) / (speed * speed * speed) -
                 3. * ds / (speed * speed) * curvature - tangent * glm::dot(curvature, curvature));
        }
    }
    return result;
}

std::optional<Curve> Bridge(const Curve& a, const Curve& b, const CurveBridge& spec) {
    auto x = InwardJet(a, spec.ends_[0]), y = InwardJet(b, spec.ends_[1]);
    if (!x || !y) {
        return {};
    }
    const auto span = glm::distance((*x)[0], (*y)[0]);
    if (!(span > 1.e-7)) {
        return {};
    }
    // A single Bezier span of minimum degree. Invert its endpoint forward differences.
    const unsigned          n = spec.ends_[0].order_ + spec.ends_[1].order_ + 1;
    std::vector<glm::dvec4> poles(n + 1);
    for (int i : {0, 1}) {
        const auto& end = spec.ends_[i];
        const auto& jet = i ? *y : *x;
        const auto  h   = span * end.tension_;
        auto        put = [&](unsigned k, P p) { poles[i ? n - k : k] = {p, 1.}; };
        put(0, jet[0]);
        if (!end.order_) {
            continue;
        }
        auto d = jet[1] * (h / n);
        put(1, jet[0] + d);
        if (end.order_ < 2) {
            continue;
        }
        auto dd = jet[2] * (h * h / (n * (n - 1)));
        put(2, jet[0] + 2. * d + dd);
        if (end.order_ == 3) {
            auto ddd = jet[3] * (h * h * h / (n * (n - 1) * (n - 2)));
            put(3, jet[0] + 3. * (d + dd) + ddd);
        }
    }
    return Span(std::move(poles), n);
}

std::optional<Curve> MovedPole(const ExactGeometry& source, const SurfaceOperation& op) {
    if (op.tool_ != T::MOVE_POLE || op.domain_ != SurfaceDomain::POINT || op.ids_.size() != 2 ||
        op.piece_ || op.amount_ != 0. || !op.pole_ || !(glm::length(*op.pole_) <= 1.e7) ||
        op.ids_[0] >= source.curves_.size()) {
        return {};
    }
    const auto&  curve  = source.curves_[op.ids_[0]];
    const auto   points = curve.Controls();
    const auto   index  = op.ids_[1];
    const size_t wrap   = WrappedPoles(curve);
    const size_t unique = points.size() - wrap - size_t(JoinedLine(curve) || JoinedSpline(curve));
    if (index >= unique) {
        return {};
    }
    std::vector<glm::dvec4> controls(points.begin(), points.end());
    for (size_t i = 0; i < points.size(); ++i) {
        if ((i + unique - (wrap ? 1 : 0)) % unique != index) {
            continue;
        }
        auto& point = controls[i];
        point       = glm::dvec4((source.origin_ + *op.pole_) * point.w, point.w);
    }
    // Preserve knots and rational weights even for imported, trimmed splines.
    return Curve::Adopt(CAD::Basis(curve.Space()), std::move(controls));
}

CurveBridge LegacyBridge(unsigned mask) {
    CurveBridge spec;
    spec.trim_ = false;
    for (int i : {0, 1}) {
        const bool forward = mask & (1u << i);
        spec.ends_[i]      = {forward ? 1. : 0., 1., 1, forward};
    }
    return spec;
}
}

CurveSection ExactGeometry::SectionOf(size_t index) const {
    const auto&  curve    = curves_.at(index);
    const P      support  = index < curve_normals_.size() ? curve_normals_[index] : P(0.);
    const auto   poles    = curve.Controls();
    const size_t wrap     = WrappedPoles(curve);
    const bool   polyline = JoinedLine(curve);
    const bool joinedSpline = JoinedSpline(curve);
    const size_t count    = poles.size() - wrap - size_t(polyline || joinedSpline);
    if (count < 2) {
        return {};
    }
    auto point = [&](size_t i) { return P(poles[i]) / poles[i].w; };
    P    center{}, u{}, normal{};
    for (size_t i = 0; i < count; ++i) {
        center += point(i);
        auto d = point(i) - point(0);
        if (glm::length(d) > glm::length(u)) {
            u = d;
        }
    }
    if (!(glm::length(u) > 1.e-8)) {
        return {};
    }
    center /= double(count);
    u = glm::normalize(u);
    for (size_t i = 1; i < count; ++i) {
        auto n = glm::cross(u, point(i) - point(0));
        if (glm::length(n) > glm::length(normal)) {
            normal = n;
        }
    }
    // A single line has no unique plane. Prefer +Z projected perpendicular to it.
    bool linear = glm::length(normal) < 1.e-8;
    if (linear) {
        P up   = std::abs(u.z) < .999 ? P(0, 0, 1) : P(0, 1, 0);
        normal = up - u * glm::dot(up, u);
    }
    normal    = glm::normalize(normal);
    int major = std::abs(normal.x) > std::abs(normal.y) ? 0 : 1;
    if (std::abs(normal.z) > std::abs(normal[major])) {
        major = 2;
    }
    if (normal[major] < 0) {
        normal = -normal;
    }
    if (glm::length(support) > .999) {
        if (linear && std::abs(glm::dot(support, u)) < 1.e-8) {
            normal = glm::normalize(support - glm::dot(support, u) * u);
        } else if (glm::dot(normal, support) < 0.) {
            normal = -normal;
        }
    }
    CurveSection section;
    if (auto arc = CAD::RecognizeCircle(curve)) {
        section.circle_center_ = arc->center_;
        center = arc->center_;
        u = glm::normalize(point(0) - center);
    }
    section.plane_ = FreePlane({center, u, glm::cross(normal, u)});
    // Use exact endpoints and line midpoints even when zoomed far past the
    // viewport tessellation. Never treat a spline's control polygon as its curve.
    if (curve.Space().Degree() == 1 && count <= 4096 && curve.Space().IsClamped()) {
        for (size_t i = 0; i < poles.size(); ++i) {
            if (i) {
                section.anchors_.push_back((point(i - 1) + point(i)) * .5);
            }
            if (!polyline || i < count) {
                section.anchors_.push_back(point(i));
            }
        }
    } else {
        auto         range = curve.Space().Range();
        const size_t n = wrap ? std::min<size_t>(count, 4096)
                         : section.circle_center_ ? (joinedSpline ? 4 : 2) : 1;
        for (size_t i = 0; i <= n - size_t(wrap != 0 || joinedSpline); ++i) {
            auto p = curve.Point(glm::mix(range.x, range.y, double(i) / n));
            if (p) {
                section.anchors_.push_back(*p);
            }
        }
    }
    if (linear || (!wrap && !polyline && !joinedSpline) || count > 4096) {
        return section;
    }
    for (size_t i = 0; i < count; ++i) {
        if (std::abs(glm::dot(point(i) - center, normal)) > 1.e-7) {
            return section;
        }
    }
    CAD::Region ring;
    if (polyline) {
        for (size_t i = 0; i < count; ++i) {
            ring.outer_.push_back(section.plane_.Local(point(i)));
        }
    } else {
        const size_t n = std::clamp<size_t>(count * 16, 96, 4096);
        for (size_t i = 0; i < n; ++i) {
            auto range = curve.Space().Range();
            auto p = curve.Point(std::lerp(range.x, range.y, double(i) / n));
            if (!p) {
                return section;
            }
            ring.outer_.push_back(section.plane_.Local(*p));
        }
    }
    if (auto fill = CAD::TriangulatePlanar(ring)) {
        section.outline_   = std::move(fill.points_);
        section.triangles_ = std::move(fill.triangles_);
    }
    return section;
}

namespace {
std::vector<Curve> PeriodicSpans(std::span<const glm::dvec4> p) {
    // Convert each uniform cubic span to its exact homogeneous Bernstein form.
    // Only the display uses a sampled polygon. Adjacent spans share a cap vertex.
    std::vector<Curve> pieces;
    for (size_t i = 0; i + 3 < p.size(); ++i) {
        const auto a = p[i], b = p[i + 1], c = p[i + 2], d = p[i + 3];
        auto       span = Curve::Adopt(
            *CAD::Basis::Uniform(3, 4),
            {(a + 4. * b + c) / 6., (2. * b + c) / 3., (b + 2. * c) / 3., (b + 4. * c + d) / 6.});
        if (!span) {
            return {};
        }
        pieces.push_back(std::move(*span));
    }
    return pieces;
}
}

std::vector<CAD::Curve> DrawingSpans(const CAD::Curve& curve) {
    if (WrappedPoles(curve)) {
        return PeriodicSpans(curve.Controls());
    }
    if (!curve.Space().IsClamped()) {
        return {};
    }
    return curve.BezierPieces();
}

bool ExactGeometry::ExtrudeCurve(const SurfaceOperation& op) {
    const auto   id     = op.ids_.front();
    const double height = op.amount_ + op.secondary_;
    if (id >= curves_.size() || std::abs(height) < 1.e-8) {
        return false;
    }
    const auto& curve   = curves_[id];
    auto        section = SectionOf(id);
    const auto& plane   = section.plane_;
    if (!(glm::length(plane.normal_) > .999)) {
        return false;
    }
    const auto axis = op.extrude_axis_.value_or(plane.normal_);
    if (op.Region() && std::abs(glm::dot(axis, plane.normal_)) < 1.e-8) return false;
    const auto shift  = -op.secondary_ * axis;
    const auto travel = height * axis;
    auto                    points = curve.Controls();
    std::vector<glm::dvec4> p(points.begin(), points.end());
    for (auto& q : p) {
        q += glm::dvec4(shift * q.w, 0.);
    }
    if (op.source_ == ExtrudeSource::CURVE) {
        // Clamp the two end spans before tensor tessellation. The interior
        // knots and poles stay unchanged, including the periodic seam tangents.
        auto basis = curve.Space();
        if (WrappedPoles(curve)) {
            const size_t n     = p.size() - 3;
            auto         start = (p[0] + 4. * p[1] + p[2]) / 6.;
            p[1]               = (2. * p[1] + p[2]) / 3.;
            p[n + 1]           = (p[n] + 2. * p[n + 1]) / 3.;
            p[0] = p[n + 2] = start;
            basis           = *CAD::Basis::Uniform(3, p.size());
        }
        auto base = Curve::Adopt(std::move(basis), std::move(p));
        if (!base) {
            return false;
        }
        auto patch = CAD::Extrude(*base, travel);
        if (!patch) {
            return false;
        }
        shapes_.emplace_back(std::move(patch));
        return true;
    }
    if (section.triangles_.empty()) {
        return false;
    }
    CAD::Body solid;
    if (JoinedLine(curve)) {
        CAD::PlaneForm frame{plane.origin_ + shift, plane.u_, plane.v_};
        solid = CAD::Extrude(CAD::Region{std::move(section.outline_), {}, frame}, travel);
    } else if (WrappedPoles(curve)) {
        auto pieces = PeriodicSpans(p);
        solid       = CAD::Extrude(pieces, travel);
    } else if (JoinedSpline(curve)) {
        auto base = Curve::Adopt(CAD::Basis(curve.Space()), std::move(p));
        if (!base) return false;
        solid = CAD::Extrude(base->BezierPieces(), travel);
    }
    if (!solid) {
        return false;
    }
    shapes_.emplace_back(std::move(solid));
    return true;
}

// Keep the fixed polygon independent of the tentative next point. Reading the
// exact poles avoids fitting the old stroke or integrating its length on every move.
std::vector<glm::dvec3> DraftPoles(const SurfaceModel& model, const SketchPlane& plane) {
    std::vector<glm::dvec3> result;
    if (!model.exact_ || model.exact_->curves_.empty()) {
        return result;
    }
    for (auto p : model.exact_->curves_.back().Controls()) {
        result.push_back(plane.Local3(P(p) / p.w));
    }
    return result;
}

std::shared_ptr<const CurveControls> InspectCurve(const SurfaceModel& model, uint32_t id) {
    if (!model.exact_ || id >= model.exact_->curves_.size()) {
        return {};
    }
    const auto& curve  = model.exact_->curves_[id];
    auto        result = std::make_shared<CurveControls>();
    result->id_        = id;
    result->degree_    = curve.Space().Degree();
    result->clamped_   = curve.Space().IsClamped();
    result->can_unjoin_ = !ChainBreaks(curve).empty();
    result->can_refit_ = result->clamped_ &&
        std::ranges::all_of(curve.Controls(), [](auto p) { return p.w == 1.; });
    const auto knots   = curve.Space().Knots();
    for (size_t i = result->degree_; i < curve.Space().Count(); ++i) {
        result->spans_ += knots[i] < knots[i + 1];
    }
    result->length_ = CAD::ArcLength(curve);
    result->poles_.reserve(curve.Controls().size());
    auto         points = curve.Controls();
    const size_t wrap   = WrappedPoles(curve);
    const bool joined = JoinedLine(curve) || JoinedSpline(curve);
    result->closed_ = wrap || joined;
    if (auto circle = CAD::RecognizeCircle(curve)) {
        result->radius_ = circle->radius_;
        result->sweep_ = glm::degrees(std::abs(circle->end_ - circle->start_));
    }
    for (size_t i = 0; i < points.size() - wrap - size_t(joined); ++i) {
        const auto& p = points[i + (wrap ? 1 : 0)];
        if (!p.w) {
            return {};
        }
        result->poles_.push_back(P(p) / p.w - model.origin_);
    }
    return result;
}

std::vector<glm::vec3> PreviewPole(const SurfaceModel& model, const SurfaceOperation& op) {
    if (!model.exact_ || op.ids_.empty() || op.ids_[0] >= model.curves_.size()) {
        return {};
    }
    auto       curve = MovedPole(*model.exact_, op);
    const auto count = model.curves_[op.ids_[0]].size();
    if (!curve || count < 2) {
        return {};
    }
    std::vector<glm::vec3> line;
    line.reserve(count);
    const auto range = curve->Space().Range();
    for (size_t i = 0; i < count; ++i) {
        auto point = curve->Point(glm::mix(range.x, range.y, double(i) / (count - 1)));
        if (!point) {
            return {};
        }
        line.emplace_back(*point - model.origin_);
    }
    return line;
}

SpatialPreview
PreviewSpatialSpline(const SketchPlane& plane, std::span<const glm::dvec3> path, SplineMode mode) {
    auto spline = FitSpline(plane, path, mode);
    if (!spline) {
        return {};
    }
    SpatialPreview preview;
    auto           poles  = spline->Controls();
    const size_t   unique = ClosedSpline(mode) ? path.size() : poles.size();
    for (size_t i = 0; i < unique; ++i) {
        const auto& p = poles[i + size_t(ClosedSpline(mode))];
        preview.poles_.push_back(plane.Local3(P(p) / p.w));
    }
    if (ClosedSpline(mode)) {
        preview.poles_.push_back(preview.poles_.front());
    }
    const size_t count = path.size() == 2 ? 1 : std::clamp<size_t>(poles.size() * 16, 128, 4096);
    preview.line_.reserve(count + 1);
    for (size_t i = 0; i <= count; ++i) {
        auto point = spline->Point(double(i) / count);
        if (!point) {
            return {};
        }
        preview.line_.push_back(plane.Local3(*point));
    }
    return preview;
}

SplinePreview
PreviewSpline(const SketchPlane& plane, std::span<const glm::dvec2> path, SplineMode mode) {
    std::vector<glm::dvec3> points;
    for (auto p : path) {
        points.emplace_back(p, 0.);
    }
    auto          spatial = PreviewSpatialSpline(plane, points, mode);
    SplinePreview result;
    for (auto p : spatial.poles_) {
        result.poles_.emplace_back(p);
    }
    for (auto p : spatial.line_) {
        result.line_.emplace_back(p);
    }
    return result;
}

bool ExactGeometry::EditCurve(const SurfaceOperation& op) {
    if ((!op.plane_ && op.ids_.empty()) || !std::isfinite(op.amount_) || op.secondary_ != 0. ||
        op.profile_ || curves_.size() > 65536 ||
        (op.piece_ >= shapes_.size() && (op.piece_ != 0 || (op.Stroke() && !op.plane_)))) {
        return false;
    }
    if (op.tool_ == T::MOVE_POLE) {
        auto changed = MovedPole(*this, op);
        if (!changed) {
            return false;
        }
        curves_[op.ids_[0]] = std::move(*changed);
        return true;
    }
    auto id = op.plane_ ? 0u : op.ids_[0];
    if (op.Stroke()) {
        if ((!op.plane_ && (op.domain_ != SurfaceDomain::FACE || op.ids_.size() != 1)) ||
            op.path_.size() < 2 || op.path_.size() > 4096) {
            return false;
        }
        auto body = op.plane_ ? nullptr : std::get_if<CAD::Body>(&shapes_[op.piece_]);
        if (!op.plane_ && (!body || id >= body->Shell().faces_.size())) {
            return false;
        }
        auto plane = op.plane_ ? std::optional{FreePlane(*op.plane_)} : FacePlane(*body, id);
        if (!plane) {
            return false;
        }
        if (op.knife_) {
            if (!body || op.plane_ || ClosedSpline(op.spline_)) return false;
            std::optional<Curve> spline;
            if (op.tool_ == T::SPLINE && op.path_.size() > 2) {
                spline = FitSpline(*plane, op.StrokePath(), op.spline_);
                if (!spline) return false;
            }
            return Knife(*body, id, *plane, op, spline);
        }
        if (CircularTool(op.tool_)) {
            if (op.amount_ != 0. || (op.tool_ == T::TANGENT_ARC && !op.plane_)) return false;
            auto arc = SolveCircular(op.tool_, op.StrokePath(), op.flip_arc_, op.tilt_circle_);
            if (!arc) return false;
            auto vector = [&](P p) {
                return p.x * plane->u_ + p.y * plane->v_ + p.z * plane->normal_;
            };
            auto normal = vector(arc->normal_);
            auto curve = Curve::Arc(plane->Point3(arc->center_), vector(arc->radial_), normal,
                                    arc->sweep_);
            if (!curve) return false;
            curves_.push_back(std::move(*curve));
            curve_normals_.push_back(normal);
            return true;
        }
        if (op.tool_ == T::SPLINE && op.spline_ != SplineMode::LEGACY) {
            auto curve = FitSpline(*plane, op.StrokePath(), op.spline_);
            if (!curve) {
                return false;
            }
            curves_.push_back(std::move(*curve));
            curve_normals_.push_back(plane->normal_);
            return true;
        }
        if (op.tool_ == T::LINE) {
            std::vector<glm::dvec4> poles;
            for (size_t i = 0; i < op.path_.size(); ++i) {
                auto p = op.StrokePoint(i);
                if (!(glm::length(p) <= 1.e6) ||
                    (i && glm::distance(p, op.StrokePoint(i - 1)) < 1.e-7)) {
                    return false;
                }
                poles.emplace_back(plane->Point3(p), 1.);
            }
            auto curve = Span(std::move(poles), 1);
            if (!curve) {
                return false;
            }
            curves_.push_back(std::move(*curve));
            curve_normals_.push_back(plane->normal_);
            return true;
        }
        std::vector<glm::dvec2> path = op.path_;
        for (const auto p : path) {
            if (!(glm::length(p) <= 1e6)) {
                return false;
            }
        }
        if (op.tool_ == T::SPIRAL) {
            if (path.size() != 2 || op.amount_ < .125 || op.amount_ > 32.) {
                return false;
            }
            const auto center = path.front(), axis = path.back() - center;
            const int  count = std::max(12, int(std::ceil(op.amount_ * 32)));
            path.clear();
            for (int i = 0; i <= count; ++i) {
                double t = double(i) / count, angle = 2. * std::numbers::pi * op.amount_ * (t - 1.);
                path.push_back(
                    center +
                    t * (std::cos(angle) * axis + std::sin(angle) * glm::dvec2(-axis.y, axis.x)));
            }
        }
        for (size_t i = 1; i < path.size(); ++i) {
            if (glm::distance(path[i - 1], path[i]) < 1e-7) {
                return false;
            }
        }
        std::vector<glm::dvec4> poles;
        auto add = [&](glm::dvec2 point) { poles.emplace_back(plane->Point(point), 1.); };
        std::optional<Curve> result;
        if (path.size() == 2) {
            for (auto point : path) {
                add(point);
            }
            result = Span(std::move(poles), 1);
        } else {
            // Legacy projects stored Hermite tangents as controls. Preserve their
            // original geometry on replay, but fit new spirals with Bezier poles.
            auto spans = op.spline_ == SplineMode::NATURAL ? CAD::FitBeziers(path, false)
                                                           : CAD::NaturalSpans(path);
            if (!spans || spans->empty()) {
                return false;
            }
            std::vector<double> knots(4, 0.);
            add(path.front());
            for (size_t i = 0; i < spans->size(); ++i) {
                for (int j = 1; j <= 3; ++j) {
                    add((*spans)[i][j]);
                }
                knots.insert(knots.end(), 3, double(i + 1) / spans->size());
            }
            knots.push_back(1.);
            auto basis = CAD::Basis::Adopt(3, std::move(knots));
            if (basis) {
                result = Curve::FromEuclidean(std::move(*basis), std::move(poles));
            }
        }
        if (!result) {
            return false;
        }
        curves_.push_back(std::move(*result));
        curve_normals_.push_back(plane->normal_);
        return true;
    }
    if (op.domain_ != SurfaceDomain::EDGE || id >= curves_.size() || !op.path_.empty()) {
        return false;
    }
    auto& curve = curves_[id];
    if (op.tool_ == T::REBUILD_CURVE) return RebuildCurves(op);
    if (op.tool_ == T::OFFSET_CURVE) return OffsetCurve(op);
    if (op.ChainEdit()) {
        if (op.piece_ || op.amount_ != 0. || op.plane_) return false;
        if (op.tool_ == T::JOIN_CURVES) return JoinChain(*this, op.ids_);
        if (op.ids_.size() != 1) return false;
        auto cuts = ChainBreaks(curve);
        if (cuts.empty() || cuts.size() > 1024 || curves_.size() + cuts.size() > 65536) return false;
        const auto range = curve.Space().Range();
        cuts.push_back(range.y);
        std::vector<Curve> parts;
        double start = range.x;
        for (double end : cuts) {
            auto segment = curve.Segment(start, end);
            if (!segment) return false;
            parts.push_back(std::move(*segment));
            start = end;
        }
        curve_normals_.resize(curves_.size(), P(0.));
        const auto normal = curve_normals_[id];
        curve = std::move(parts.front());
        for (size_t i = 1; i < parts.size(); ++i) {
            curves_.push_back(std::move(parts[i]));
            curve_normals_.push_back(normal);
        }
        return true;
    }
    if (op.RefineCurve()) {
        if (op.ids_.size() != 1 || op.piece_ || !curve.Space().IsClamped()) return false;
        const auto degree = curve.Space().Degree();
        std::optional<Curve> updated;
        if (op.tool_ == T::INSERT_U) {
            if (!(op.amount_ > 0. && op.amount_ < 100.)) return false;
            const auto range = curve.Space().Range();
            updated = curve.Insert(std::lerp(range.x, range.y, op.amount_ * .01));
        } else {
            if (op.amount_ != 0. || degree >= 16) return false;
            updated = CAD::ElevateDegreeChecked(curve, degree + 1, 1.e-7);
        }
        if (!updated) return false;
        curve = std::move(*updated);
        return true;
    }
    if (op.ReverseCurve()) {
        if (op.ids_.size() != 1 || op.piece_ != 0 || op.amount_ != 0.) return false;
        auto reversed = curve.ReversedChecked();
        if (!reversed) return false;
        curve = std::move(*reversed);
        return true;
    }
    if (op.tool_ == T::BRIDGE) {
        if (op.ids_.size() != 2 || op.ids_[1] >= curves_.size() || op.ids_[1] == id ||
            op.amount_ < 0 || op.amount_ > 3 || std::floor(op.amount_) != op.amount_) {
            return false;
        }
        const auto spec   = op.bridge_.value_or(LegacyBridge(unsigned(op.amount_)));
        auto       bridge = Bridge(curve, curves_[op.ids_[1]], spec);
        if (!bridge) {
            return false;
        }
        if (spec.trim_) {
            std::array<std::optional<Curve>, 2> trimmed;
            for (int i : {0, 1}) {
                const auto& end = spec.ends_[i];
                if (end.parameter_ == 0 || end.parameter_ == 1) {
                    continue;
                }
                const auto&  source = curves_[op.ids_[i]];
                const auto   r      = source.Space().Range();
                const double t      = std::lerp(r.x, r.y, end.parameter_);
                trimmed[i] = end.forward_ ? source.Segment(r.x, t) : source.Segment(t, r.y);
                if (!trimmed[i]) {
                    return false;
                }
            }
            for (int i : {0, 1}) {
                if (trimmed[i]) {
                    curves_[op.ids_[i]] = std::move(*trimmed[i]);
                }
            }
        }
        curves_.push_back(std::move(*bridge));
        curve_normals_.emplace_back(0.);
        return true;
    }
    if (op.ids_.size() != 1 || op.amount_ < 0 || op.amount_ > 1.) {
        return false;
    }
    const auto   range = curve.Space().Range();
    const double t     = glm::mix(range.x, range.y, op.amount_);
    if (op.tool_ == T::SPLIT_CURVE) {
        auto pair = curve.Split(t);
        if (!pair) {
            return false;
        }
        curve = std::move(pair->first);
        curves_.push_back(std::move(pair->second));
        curve_normals_.push_back(curve_normals_.at(id));
        return true;
    }
    if (op.tool_ != T::TRIM || curves_.size() > 1024) {
        return false;
    }
    auto start = range.x, end = range.y;
    for (size_t i = 0; i < curves_.size(); ++i) {
        if (i == id) {
            continue;
        }
        auto crossings = CAD::Crossings(curve, curves_[i]);
        if (!crossings) {
            return false;
        }
        for (const auto& crossing : *crossings) {
            const auto u = crossing.parameters_.x;
            if (u < t) {
                start = std::max(start, u);
            } else {
                end = std::min(end, u);
            }
        }
    }
    std::vector<Curve> keep;
    if (start > range.x + 1e-9) {
        auto segment = curve.Segment(range.x, start);
        if (!segment) {
            return false;
        }
        keep.push_back(*segment);
    }
    if (end < range.y - 1e-9) {
        auto segment = curve.Segment(end, range.y);
        if (!segment) {
            return false;
        }
        keep.push_back(*segment);
    }
    auto support = curve_normals_.at(id);
    curve_normals_.erase(curve_normals_.begin() + id);
    curve_normals_.insert(curve_normals_.end(), keep.size(), support);
    curves_.erase(curves_.begin() + id);
    curves_.insert(curves_.end(), keep.begin(), keep.end());
    return true;
}

std::optional<std::array<BridgeHandle, 2>> BridgeHandles(
    const SurfaceModel&     source,
    const SurfaceOperation& op) {
    if (!source.exact_ || !op.bridge_ || !op.bridge_->Valid() || op.ids_.size() != 2) {
        return {};
    }
    const auto&                 curves = source.exact_->curves_;
    const auto&                 ends   = op.bridge_->ends_;
    std::array<BridgeHandle, 2> handles;
    for (int i : {0, 1}) {
        if (op.ids_[i] >= curves.size()) {
            return {};
        }
        auto jet = InwardJet(curves[op.ids_[i]], ends[i]);
        if (!jet) {
            return {};
        }
        handles[i].point_ = (*jet)[0] - source.origin_;
        handles[i].axis_  = ends[i].order_ ? glm::vec3((*jet)[1]) : glm::vec3(0);
    }
    const float unit =
        glm::distance(handles[0].point_, handles[1].point_) / (1 + ends[0].order_ + ends[1].order_);
    for (auto& handle : handles) {
        handle.axis_ *= unit;
    }
    return handles;
}

std::vector<CurveComb> BridgeCombs(const SurfaceModel& model, const SurfaceOperation& op) {
    if (!model.exact_ || !op.bridge_ || op.ids_.size() != 2) {
        return {};
    }
    const auto& curves = model.exact_->curves_;
    if (curves.size() < 3 || std::max(op.ids_[0], op.ids_[1]) >= curves.size() - 1) {
        return {};
    }
    const auto&            bridge = model.curves_.back();
    const double           span   = glm::distance(bridge.front(), bridge.back());
    std::vector<CurveComb> result;
    // Share one scale between both sources and the bridge to show curvature jumps.
    for (auto id : {op.ids_[0], uint32_t(curves.size() - 1), op.ids_[1]}) {
        const auto& curve = curves[id];
        CurveComb   run;
        for (int i = 0; i <= 48; ++i) {
            auto jet = InwardJet(curve, {i / 48., 1., 2, i == 48});
            if (!jet) {
                if (!run.empty()) {
                    result.push_back(std::move(run));
                }
                run.clear();
                continue;
            }
            auto       p = (*jet)[0] - model.origin_;
            const auto k = (*jet)[2];
            auto       tip =
                p - k * std::min(.12 * span * span, span * .6 / std::max(1.e-12, glm::length(k)));
            run.push_back({glm::vec3(p), glm::vec3(tip)});
        }
        if (!run.empty()) {
            result.push_back(std::move(run));
        }
    }
    return result;
}
}
