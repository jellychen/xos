/**
 * @file axial-piece.cc
 * @brief Clips meridians at boundary crossings and merges consecutive kept intervals.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "axial-piece.h"
#include "body-query.h"
#include "meridian.h"
#include "solid/affine/orthogonal.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;
using Detail::Meridian;
using Pieces           = std::vector<AxialPiece>;
constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Evaluates the analytic meridian at a length or angle.
 * @param m Meridian.
 * @param t Parameter on its line or circle.
 * @return World position.
 */
Point At(const Meridian& m, double t) noexcept {
    if (!m.radius_) {
        return m.origin_ + m.x_ * t;
    }
    return m.origin_ + (m.x_ * std::cos(t) + m.y_ * std::sin(t)) * *m.radius_;
}

/**
 * @brief Drops a boundary crossing onto one meridian.
 * @param m Meridian.
 * @param p Crossing point.
 * @return Distance and parameter of the closest point.
 */
glm::dvec2 Foot(const Meridian& m, Point p) noexcept {
    const auto w = p - m.origin_;
    const auto x = glm::dot(w, m.x_);
    if (!m.radius_) {
        const auto t = m.ray_ ? std::max(0., x) : x;
        return {glm::distance(p, At(m, t)), t};
    }
    const auto y = glm::dot(w, m.y_);
    auto       t = std::atan2(y, x);
    if (t < 0.) {
        t += kTurn;
    }
    return {
        std::hypot(std::sqrt(x * x + y * y) - *m.radius_, glm::dot(w, glm::cross(m.x_, m.y_))), t};
}

/**
 * @brief Tests a meridian midpoint against trims without interpreting an unsupported query as a
 * miss.
 * @param body Immutable source.
 * @param query Reusable face index.
 * @param face Selected face.
 * @param p Meridian midpoint.
 * @param tol Record tolerance.
 * @return Membership or no value if the trim cannot be classified.
 */
std::optional<bool>
Inside(const Body& body, const BodyQuery& query, std::size_t face, Point p, double tol) {
    if (const auto hit = query.Contains(face, p, tol)) {
        return hit;
    }
    const auto& geometry = body.Shell().geometry_;
    if (!geometry) {
        return {};
    }
    if (geometry->ball_) {
        return true;
    }
    if (!query.UVBounds(face) || !geometry->surfaces_[face].ControlNet()) {
        return {};
    }
    const auto foot = query.FaceSurfaceClosest(face, p);
    if (!foot) {
        return {};
    }
    return glm::distance(p, foot.point_) <= tol;
}

/**
 * @brief Merges adjacent accepted intervals, including the circular wrap.
 * @param m Analytic meridian.
 * @param cuts Sorted unique parameters.
 * @param inside Midpoint classifier.
 * @param out Appended section pieces.
 * @return False when the classifier cannot prove membership.
 */
template <class Classifier>
bool Trim(const Meridian& m, std::span<const double> cuts, const Classifier& inside, Pieces& out) {
    const bool circle = m.radius_.has_value();
    if (!circle && cuts.size() < 2) {
        return true;
    }
    const auto count    = circle ? std::max<std::size_t>(1, cuts.size()) : cuts.size() - 1;
    const auto begin    = out.size();
    bool       previous = false, first = false, whole = circle;
    double     runStart = 0.;
    for (std::size_t i = 0; i < count; ++i) {
        const double lo = cuts.empty() ? 0. : cuts[i];
        const double hi =
            i + 1 < cuts.size() ? cuts[i + 1] : (cuts.empty() ? 0. : cuts.front()) + kTurn;
        const auto keep = inside(At(m, .5 * (lo + hi)));
        if (!keep) {
            return false;
        }
        if (i == 0) {
            first = *keep;
        }
        whole &= *keep;
        if (*keep) {
            if (previous) {
                out.back().end_ = At(m, hi);
            } else {
                runStart = lo;
                out.push_back(
                    {circle ? AxialPieceKind::ARC : AxialPieceKind::LINE,
                     At(m, lo),
                     At(m, hi),
                     circle ? m.origin_ : Point{},
                     m.radius_.value_or(0.)});
            }
        }
        previous = *keep;
    }
    if (whole) {
        out.back() = {AxialPieceKind::CIRCLE, {}, {}, m.origin_, *m.radius_};
    } else if (circle && first && previous) {
        out[begin].start_ = At(m, runStart - kTurn);
        out.pop_back();
    }
    return true;
}

/**
 * @brief Computes trim crossings and assigns each cut to the nearest meridian.
 * @param body Immutable source.
 * @param face Selected face.
 * @param plane Cutting frame.
 * @param caps Whether planes are accepted.
 * @return Clipped pieces or no value when unsupported.
 */
std::optional<Pieces>
Section(const Body& body, std::size_t face, const PlaneForm& plane, bool caps) {
    const auto support = AnalyticFace(body, face);
    if (!support || (!caps && support->kind_ == FaceSurfaceKind::PLANE)) {
        return {};
    }
    auto normal = glm::cross(plane.du_, plane.dv_);
    if (!Detail::Unitize(normal) || !Detail::Finite(plane.origin_)) {
        return {};
    }
    const auto box = Detail::AxisCorners(body);
    if (!box) {
        return {};
    }
    const auto&             shell = body.Shell();
    const auto&             g     = shell.geometry_;
    const auto              tol   = std::max(2. * ZoneTolerance(), g ? g->uncertainty_ : 0.);
    std::array<Meridian, 2> lines;
    const auto count = Detail::Meridians(*support, plane.origin_, normal, *box, tol, lines);
    if (!count) {
        return {};
    }
    std::array<std::vector<double>, 2> cuts;
    for (auto e : body.FaceEdgeIndices(face)) {
        std::optional<Curve> segment;
        if (!g || !g->curves_[e]) {
            const auto edge = shell.edges_[e];
            segment         = Curve::LineChecked(
                shell.vertices_[shell.uses_[edge.x].vertex_],
                shell.vertices_[shell.uses_[edge.y].vertex_]);
            if (!segment) {
                return {};
            }
        }
        const auto hits = PlaneCrossings(segment ? *segment : *g->curves_[e], plane);
        if (!hits) {
            return {};
        }
        for (auto uv : *hits) {
            const auto point = plane.origin_ + plane.du_ * uv.x + plane.dv_ * uv.y;
            if (!Detail::Finite(point)) {
                return {};
            }
            const auto a = Foot(lines[0], point);
            if (count == 2) {
                const auto b = Foot(lines[1], point);
                if (b.x < a.x) {
                    cuts[1].push_back(b.y);
                    continue;
                }
            }
            cuts[0].push_back(a.y);
        }
    }
    const BodyQuery query(body);
    const auto      inside = [&](Point p) { return Inside(body, query, face, p, tol); };
    Pieces          out;
    for (unsigned i = 0; i < count; ++i) {
        const auto& m  = lines[i];
        auto&       ts = cuts[i];
        if (m.ray_) {
            ts.push_back(0.);
        }
        std::sort(ts.begin(), ts.end());
        const auto near = [&](double x, double y) {
            return m.radius_.value_or(1.) * std::abs(x - y) <= tol;
        };
        ts.erase(std::unique(ts.begin(), ts.end(), near), ts.end());
        if (m.radius_ && ts.size() > 1 && near(ts.back(), ts.front() + kTurn)) {
            ts.pop_back();
        }
        if (!Trim(m, ts, inside, out)) {
            return {};
        }
    }
    return out;
}
}

/**
 * @brief Trims analytic meridians to a face, including planar caps.
 * @param body Source solid.
 * @param face Face to section.
 * @param plane Axial cutting plane.
 * @return Ordered section pieces or no value if the plane is not axial or trimming fails.
 */
std::optional<std::vector<AxialPiece>>
RevolvedFaceSection(const Body& body, std::size_t face, const PlaneForm& plane) {
    return Section(body, face, plane, true);
}

/**
 * @brief Trims a nonplanar analytic face through its axis.
 * @param body Source solid.
 * @param face Face to section.
 * @param plane Axial cutting plane.
 * @return Lines, arcs or circles, absent on planar or unsupported faces.
 */
std::optional<std::vector<AxialPiece>>
AxialFaceSection(const Body& body, std::size_t face, const PlaneForm& plane) {
    return Section(body, face, plane, false);
}

}
