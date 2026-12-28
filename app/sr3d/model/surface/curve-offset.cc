/** Planar offsets in model units. The display tessellation never supplies control points. */
#include "exact.h"
#include "solid/curve/segment-intersection.h"
#include "solid/sketch/region-query.h"
#include "solid/tessellation/planar-mesh.h"
#include <algorithm>
#include <numeric>

namespace XOS::Sr3d::Detail {
namespace {
using P = glm::dvec3;
using UV = glm::dvec2;
using Curve = CAD::Curve;

double Cross(UV a, UV b) { return a.x * b.y - a.y * b.x; }

struct Path {
    Curve curve;
    SketchPlane plane;
    OffsetGuide guide;
    std::optional<P> center;
    double sign = 1.;
    bool closed{};
    std::vector<UV> vertices;
};

std::optional<Path> Prepare(const ExactGeometry& source, const std::vector<uint32_t>& ids) {
    if (ids.empty() || ids.size() > 1024) return {};
    ExactGeometry scratch;
    std::vector<bool> used(source.curves_.size());
    for (auto id : ids) {
        if (id >= used.size() || used[id]) return {};
        used[id] = true;
        scratch.curves_.push_back(source.curves_[id]);
        scratch.curve_normals_.push_back(id < source.curve_normals_.size() ? source.curve_normals_[id] : P(0.));
    }
    if (ids.size() > 1) {
        SurfaceOperation join{SurfaceTool::JOIN_CURVES, SurfaceDomain::EDGE, 0, {}, 2, 0.};
        join.ids_.resize(ids.size());
        std::iota(join.ids_.begin(), join.ids_.end(), 0u);
        if (!scratch.EditCurve(join)) return {};
    }
    auto section = scratch.SectionOf(0);
    Path path{std::move(scratch.curves_[0]), std::move(section.plane_), {}, section.circle_center_, 1., false, {}};
    const auto normal = path.plane.normal_;
    if (!(glm::length(normal) > .999)) return {};
    const auto& c = path.curve;
    const auto range = c.Space().Range();
    const auto jet = c.Jet(std::midpoint(range.x, range.y), 1);
    if (!jet || !(glm::length((*jet)[1]) > 1.e-10)) return {};
    for (auto h : c.Controls()) {
        if (!(h.w > 0.)) return {};
        auto p = path.plane.Local3(P(h) / h.w);
        if (!(std::abs(p.z) < 1.e-7)) return {};
        if (c.Space().Degree() == 1) path.vertices.emplace_back(p);
    }
    auto& grip = path.guide;
    grip.point_ = (*jet)[0];
    grip.axis_ = glm::normalize(glm::cross((*jet)[1], normal));
    if (path.center) {
        grip.axis_ = glm::normalize(grip.point_ - *path.center);
    } else if (!path.vertices.empty()) {
        const auto& v = path.vertices;
        if (!c.Space().IsClamped() || v.size() > 4097) return {};
        double area = 0.;
        size_t best = 1;
        for (size_t i = 1; i < v.size(); ++i) {
            if (glm::distance(v[i], v[i-1]) < 1.e-8) return {};
            area += Cross(v[i-1], v[i]);
            if (glm::distance(v[i], v[i-1]) > glm::distance(v[best], v[best-1])) best = i;
        }
        if (v.front() == v.back()) {
            if (section.triangles_.empty()) return {};
            path.sign = area < 0. ? -1. : 1.;
        }
        const auto a = path.plane.Point(v[best-1]), b = path.plane.Point(v[best]);
        grip.point_ = (a + b) * .5;
        grip.axis_ = path.sign * glm::normalize(glm::cross(b - a, normal));
    } else {
        grip.fitted_ = true;
        path.closed = c.IsClosed() || !section.triangles_.empty();
        if (path.closed) {
            if (section.triangles_.empty()) return {};
            // Determine winding from the actual curve, independent of triangulation orientation.
            double area = 0.;
            auto start = c.Point(range.x);
            if (!start) return {};
            UV prev = path.plane.Local(*start);
            for (int i = 1; i <= 128; ++i) {
                auto p = c.Point(std::lerp(range.x, range.y, i / 128.));
                if (!p) return {};
                auto next = path.plane.Local(*p);
                area += Cross(prev, next);
                prev = next;
            }
            path.sign = area < 0. ? -1. : 1.;
            grip.axis_ *= path.sign;
        }
    }
    return path;
}

// Exclude non-adjacent contacts including overlaps. The broad phase keeps the common
// case linear after sorting and bounds the work for densely folded input.
bool SimplePath(const std::vector<P>& path, bool closed) {
    struct Edge { P lo, hi; size_t index; };
    std::vector<Edge> edges;
    for (size_t i = 1; i < path.size(); ++i) {
        if (!(glm::distance(path[i-1], path[i]) > 1.e-9)) return false;
        edges.push_back({glm::min(path[i-1], path[i]), glm::max(path[i-1], path[i]), i});
    }
    std::ranges::sort(edges, {}, [](const Edge& edge) { return edge.lo.x; });
    for (size_t i = 0; i < edges.size(); ++i) {
        auto& a = edges[i];
        for (size_t j = i+1; j < edges.size(); ++j) {
            auto& b = edges[j];
            if (b.lo.x > a.hi.x + 1.e-8) break;
            if (b.lo.y > a.hi.y + 1.e-8 || b.hi.y < a.lo.y - 1.e-8 ||
                b.lo.z > a.hi.z + 1.e-8 || b.hi.z < a.lo.z - 1.e-8) continue;
            auto [k, l] = std::minmax(a.index, b.index);
            if (l == k + 1 || (closed && k == 1 && l == edges.size())) continue;
            auto contact = CAD::IntersectSegments({path[k-1], path[k]}, {path[l-1], path[l]}, 1.e-8);
            if (!contact || contact->count_) return false;
        }
    }
    return true;
}

std::optional<Curve> OffsetLines(const Path& path, double distance) {
    const auto& v = path.vertices;
    std::vector<UV> points;
    if (v.front() == v.back()) {
        std::vector<CAD::SketchSegment> loop;
        for (size_t i = 1; i < v.size(); ++i) loop.emplace_back(CAD::PlanarLine{v[i-1], v[i]});
        auto moved = CAD::OffsetLoop(loop, distance * path.sign);
        if (!moved) return {};
        for (const auto& edge : *moved) {
            if (edge) points.push_back(std::get<CAD::PlanarLine>(*edge)[0]);
        }
        if (points.size() < 3) return {};
        CAD::Region region;
        region.outer_ = points;
        if (!CAD::TriangulatePlanar(region)) return {};
        points.push_back(points.front());
    } else {
        auto right = [](UV t) { return UV(t.y, -t.x); };
        auto prev = glm::normalize(v[1] - v[0]);
        points.push_back(v.front() + distance * right(prev));
        for (size_t i = 1; i + 1 < v.size(); ++i) {
            auto next = glm::normalize(v[i+1] - v[i]);
            double divisor = 1. + glm::dot(prev, next);
            if (divisor < 1.e-8) return {};
            points.push_back(v[i] + distance * right(prev + next) / divisor);
            prev = next;
        }
        points.push_back(v.back() + distance * right(prev));
        for (size_t i = 1; i < points.size(); ++i) {
            if (!(glm::dot(points[i] - points[i-1], v[i] - v[i-1]) > 0.)) return {};
        }
    }
    std::vector<glm::dvec4> poles;
    std::vector<P> trace;
    for (auto p : points) {
        trace.push_back(path.plane.Point(p));
        poles.emplace_back(trace.back(), 1.);
    }
    if (!SimplePath(trace, points.front() == points.back())) return {};
    auto basis = CAD::Basis::Uniform(1, poles.size());
    if (!basis) return {};
    return Curve::Adopt(std::move(*basis), std::move(poles));
}

// Interpolate offset position and derivative at each end of a cubic. Reject singular
// tangents and locally inverted offsets instead of continuing beyond a cusp.
std::optional<Curve> OffsetSpline(const Path& path, double distance) {
    struct Sample { P point, tangent; };
    const auto& c = path.curve;
    auto sample = [&](double t, bool left = false) -> std::optional<Sample> {
        auto jet = c.Jet(t, 2, left);
        if (!jet) return {};
        auto v = (*jet)[1], a = (*jet)[2];
        double speed = glm::length(v);
        if (!(speed > 1.e-10)) return {};
        auto n = glm::cross(v / speed, path.plane.normal_);
        double factor = 1. - distance * glm::dot(a, n) / (speed * speed);
        if (!(factor > 1.e-7)) return {};
        return Sample{(*jet)[0] + distance * n, factor * v};
    };
    const auto& basis = c.Space();
    const auto knots = basis.Knots();
    std::vector<glm::dvec4> poles;
    std::vector<double> breaks(4, basis.Range().x);
    std::vector<P> trace;
    auto fit = [&](auto&& self, double lo, double hi, int depth) -> bool {
        auto start = sample(lo), end = sample(hi, true);
        if (!start || !end || poles.size() > 3072) return false;
        if (!poles.empty() && glm::distance(P(poles.back()), start->point) > 1.e-7) return false;
        auto p = start->point + start->tangent * ((hi - lo) / 3.);
        auto q = end->point - end->tangent * ((hi - lo) / 3.);
        for (int i = 1; i < 8; ++i) {
            double t = i / 8., s = 1. - t;
            auto actual = sample(std::lerp(lo, hi, t));
            if (!actual) return false;
            auto approx = s*s*s*start->point + 3.*s*s*t*p + 3.*s*t*t*q + t*t*t*end->point;
            if (glm::distance(approx, actual->point) > .0001) {
                double mid = std::midpoint(lo, hi);
                return depth < 14 && self(self, lo, mid, depth + 1) && self(self, mid, hi, depth + 1);
            }
        }
        if (poles.empty()) {
            poles.emplace_back(start->point, 1.);
            trace.push_back(start->point);
        }
        for (int i = 1; i <= 4; ++i) {
            double t = i / 4., s = 1. - t;
            trace.push_back(s*s*s*start->point + 3.*s*s*t*p + 3.*s*t*t*q + t*t*t*end->point);
        }
        poles.emplace_back(p, 1.);
        poles.emplace_back(q, 1.);
        poles.emplace_back(end->point, 1.);
        breaks.insert(breaks.end(), 3, hi);
        return true;
    };
    for (size_t i = basis.Degree(); i < basis.Count(); ++i) {
        if (knots[i] < knots[i+1] && !fit(fit, knots[i], knots[i+1], 0)) return {};
    }
    if (poles.empty() || !SimplePath(trace, path.closed)) return {};
    if (path.closed) {
        if (glm::distance(P(poles.front()), P(poles.back())) > 1.e-7) return {};
        poles.back() = poles.front();
    }
    breaks.push_back(basis.Range().y);
    auto space = CAD::Basis::Adopt(3, std::move(breaks));
    if (!space) return {};
    return Curve::Adopt(std::move(*space), std::move(poles));
}
}

std::optional<OffsetGuide> CurveOffsetGuide(const SurfaceModel& model, const std::vector<uint32_t>& ids) {
    if (!model.exact_) return {};
    auto path = Prepare(*model.exact_, ids);
    if (!path) return {};
    path->guide.point_ -= model.origin_;
    return path->guide;
}

bool ExactGeometry::OffsetCurve(const SurfaceOperation& op) {
    if (op.plane_ || op.piece_ || curves_.size() >= 65536 || std::abs(op.amount_) < 1.e-8 ||
        std::abs(op.amount_) > 1.e6) return false;
    auto path = Prepare(*this, op.ids_);
    if (!path) return false;
    std::optional<Curve> result;
    if (path->center) {
        const auto radius = glm::distance(path->guide.point_, *path->center);
        if (!(radius + op.amount_ > 1.e-7)) return false;
        auto poles = path->curve.Controls();
        std::vector<glm::dvec4> scaled;
        for (auto h : poles) {
            auto delta = P(h) - *path->center * h.w;
            scaled.push_back(h + glm::dvec4(delta * (op.amount_ / radius), 0.));
        }
        result = Curve::Create(path->curve.Space(), scaled);
    } else if (!path->vertices.empty()) {
        result = OffsetLines(*path, op.amount_);
    } else {
        result = OffsetSpline(*path, op.amount_ * path->sign);
    }
    if (!result) return false;
    curve_normals_.resize(curves_.size(), P(0.));
    curves_.push_back(std::move(*result));
    curve_normals_.push_back(path->plane.normal_);
    return true;
}
}
