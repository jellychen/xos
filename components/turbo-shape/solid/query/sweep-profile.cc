/**
 * @file sweep-profile.cc
 * @brief Verifies straight ruled walls and projects to trimmed lines and rational circles.
 * @details Uses the existing circular frame and bounded surface certificates. See solid/NOTICE.
 */

#include "sweep-profile.h"

#include "solid/nurbs/homogeneous.h"
#include "solid/surface/revolved-patch.h"
#include "solid/topo/periodic-turn.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;

/**
 * @brief Tests that the two circular edges are the full rows of the same translated net.
 * @param net Surface with U along the edge and V along the travel.
 * @param base Exact boundary on the first cap.
 * @param top Exact boundary on the terminal cap.
 * @param translation Common displacement vector.
 * @param tolerance Model-space allowance for arithmetic roundoff.
 * @return True only for an exact complete ruled patch with no internal trim.
 */
bool Translated(
    const Tensor& net,
    const Curve&  base,
    const Curve&  top,
    Point         translation,
    double        tolerance) {
    const auto a = base.Controls(), b = top.Controls();
    const auto n = a.size();
    if (net.basis_[0] != base.Space() || top.Space() != base.Space() ||
        net.basis_[1].Count() != 2 || net.basis_[1].Degree() != 1 || n < 3 || n % 2 == 0) {
        return false;
    }
    for (std::size_t i = 0; i < n; ++i) {
        if (a[i].w <= 0. || a[i].w != b[i].w || net.controls_[i] != a[i] ||
            net.controls_[n + i] != b[i] ||
            glm::length(Point(b[i] - a[i]) - translation * a[i].w) > tolerance * a[i].w) {
            return false;
        }
    }
    return true;
}

}

/**
 * @brief Matches only the complete two-ring incidence of an undrafted straight extrusion.
 * @param body Validated input shell.
 * @return Shared planar spans or no value if a wall cannot be certified.
 */
std::shared_ptr<const SweepQuery> SweepQuery::Read(const Body& source) {
    const auto& geometry = source.Shell().geometry_;
    if (!geometry || geometry->ball_) {
        return {};
    }
    const auto* turn = geometry->turn_.get();
    if (turn && (!turn->Charts() || turn->ProfileFace(0) != 0u || turn->ProfileFace(1) != 1u)) {
        return {};
    }
    const auto& body  = turn ? turn->Charts() : source;
    const auto& shell = body.Shell();
    const auto& g     = shell.geometry_;
    if (!g || g->turn_ || g->ball_ || shell.faces_.size() < 4) {
        return {};
    }
    const auto n = shell.faces_.size() - 2;
    if (shell.vertices_.size() != 2 * n || shell.edges_.size() != 3 * n ||
        body.FaceEdges(0).size() != n || body.FaceEdges(1).size() != n || !g->reversed_[0] ||
        g->reversed_[1]) {
        return {};
    }
    const auto* base = std::get_if<PlaneForm>(g->surfaces_[0].Form());
    const auto* top  = std::get_if<PlaneForm>(g->surfaces_[1].Form());
    if (!base || !top || top->du_ != base->du_ || top->dv_ != base->dv_) {
        return {};
    }
    const auto travel = top->origin_ - base->origin_;
    const auto height = glm::length(travel);
    if (!(height > 0.)) {
        return {};
    }
    const auto axis = travel / height;
    if (glm::length(glm::cross(base->du_, base->dv_) - axis) > 1.e-12) {
        return {};
    }
    auto result     = std::make_shared<SweepQuery>();
    result->height_ = height;
    result->origin_ = base->origin_;
    result->axis_   = axis;
    result->up_     = glm::normalize(base->dv_);
    result->spans_.reserve(n);
    result->offsets_.reserve(n + 1);
    const auto scale =
        std::max({1., height, glm::length(base->origin_), glm::length(top->origin_)});
    const auto tolerance = std::min(1.e-9, 512. * std::numeric_limits<double>::epsilon() * scale);
    bool       curved    = false;
    for (std::size_t i = 0; i < n; ++i) {
        const auto f    = i + 2;
        const auto wall = body.FaceEdges(f);
        if (wall.size() != 4 || body.FaceLoops(f).size() != 1 || g->Band(f) || g->reversed_[f]) {
            return {};
        }
        const auto j    = wall[1].vertex_;
        const auto mate = [&](int k) {
            return shell.loops_[shell.uses_[wall[k].twin_].loop_].face_;
        };
        if (wall[0].vertex_ != i || j >= n || wall[2].vertex_ != j + n ||
            wall[3].vertex_ != i + n || mate(0) != 0 || mate(2) != 1 || g->curves_[wall[1].edge_] ||
            g->curves_[wall[3].edge_]) {
            return {};
        }
        const auto a = shell.vertices_[i], b = shell.vertices_[j];
        if (std::abs(glm::dot(a - base->origin_, axis)) > tolerance ||
            glm::length(shell.vertices_[i + n] - a - travel) > tolerance) {
            return {};
        }
        const auto target = turn ? turn->ProfileFace(static_cast<unsigned>(f)).value_or(0) : f;
        if (target == result->offsets_.size() + 2) {
            result->offsets_.push_back(result->spans_.size());
        } else if (target < 2 || target != result->offsets_.size() + 1) {
            return {};
        }
        const auto& lower = g->curves_[wall[0].edge_];
        const auto& upper = g->curves_[wall[2].edge_];
        if (!lower && !upper) {
            if (!std::get_if<PlaneForm>(g->surfaces_[f].Form()) || a == b) {
                return {};
            }
            result->spans_.push_back({a, b, {}, 0., target});
            continue;
        }
        const auto* net = g->surfaces_[f].ControlNet();
        if (!lower || !upper || !net || !Translated(*net, *lower, *upper, travel, tolerance)) {
            return {};
        }
        PlaneForm  circle;
        const auto radius = CircularFrame(*lower, circle);
        if (!(radius > 0.) ||
            glm::length(glm::cross(glm::cross(circle.du_, circle.dv_), axis)) > 1.e-12) {
            return {};
        }
        const auto row = lower->Controls();
        const auto at  = [&](std::size_t k) { return Point(row[k]) / row[k].w; };
        if (glm::distance(at(0), a) > tolerance ||
            glm::distance(at(row.size() - 1), b) > tolerance) {
            return {};
        }
        for (std::size_t k = 2; k < row.size(); k += 2) {
            /*
             * Two evaluations of a shared seam can differ by one ulp. Use the
             * shell's single vertex in both half-open crossing decisions.
             */
            const auto start = k == 2 ? a : at(k - 2), end = k + 1 == row.size() ? b : at(k);
            if (glm::dot(start - circle.origin_, end - circle.origin_) <
                -1.e-12 * radius * radius) {
                return {};
            }
            result->spans_.push_back({start, end, circle.origin_, radius, target});
        }
        curved = true;
    }
    if (result->offsets_.size() + 2 != source.Shell().faces_.size()) {
        return {};
    }
    result->offsets_.push_back(result->spans_.size());
    return curved ? result : nullptr;
}

/**
 * @brief Splits each circular span at the query's radial foot before the crossing test.
 * @details Both resulting chords lie on the same respective sides of the radial line as
 * their arcs, so each chord replacement preserves the winding around the query.
 * @param point Query on the first deck.
 * @param face Face number, either cap requests all spans.
 * @return Nearest planar point, originating wall and odd crossing count.
 */
std::tuple<Point, std::size_t, bool> SweepQuery::Closest(Point point, std::size_t face) const {
    double      best = std::numeric_limits<double>::infinity();
    Point       nearest{};
    std::size_t wall   = 0;
    bool        inside = false;
    const auto  cross  = [&](Point a, Point b) { return glm::dot(glm::cross(a, b), axis_); };
    const auto  count  = [&](Point a, Point b) {
        if (face >= 2) {
            return;
        }
        a -= point;
        b -= point;
        const bool positive = glm::dot(b, up_) > 0.;
        if ((glm::dot(a, up_) > 0.) != positive && (cross(a, b) > 0.) == positive) {
            inside = !inside;
        }
    };
    const auto start = face < 2 ? 0 : offsets_[face - 2],
               end   = face < 2 ? spans_.size() : offsets_[face - 1];
    for (auto i = start; i < end; ++i) {
        const auto& s = spans_[i];
        Point       foot{};
        if (s.radius_ == 0.) {
            const auto d = s.b_ - s.a_;
            foot = s.a_ + std::clamp(glm::dot(point - s.a_, d) / glm::dot(d, d), 0., 1.) * d;
            count(s.a_, s.b_);
        } else {
            /*
             * Recovering a rational circle can move its center slightly off the cap.
             * Normalizing that axial residual at the center would put the radial
             * foot out of plane and introduce a false crossing through the query.
             */
            const auto a = s.a_ - s.center_, b = s.b_ - s.center_;
            const auto v      = glm::cross(axis_, glm::cross(point - s.center_, axis_));
            const auto sign   = cross(a, b);
            const auto length = glm::length(v);
            if (length > 0. && cross(a, v) * sign >= 0. && cross(v, b) * sign >= 0.) {
                foot = s.center_ + s.radius_ * (v / length);
                count(s.a_, foot);
                count(foot, s.b_);
            } else {
                foot = glm::distance(point, s.a_) < glm::distance(point, s.b_) ? s.a_ : s.b_;
                count(s.a_, s.b_);
            }
        }
        const auto distance = glm::distance(foot, point);
        if (distance < best) {
            best    = distance;
            nearest = foot;
            wall    = s.face_;
        }
    }
    return {nearest, wall, inside};
}

/**
 * @brief Projects onto material on a cap or the bounded side of a wall.
 * @param face Selected face of the matched sweep.
 * @param point World-space input.
 * @return Nearest point or no value on arithmetic failure.
 */
std::optional<Point> SweepQuery::Foot(std::size_t face, Point point) const {
    if (face >= 2 && face - 1 >= offsets_.size()) {
        return {};
    }
    const auto h                    = glm::dot(point - origin_, axis_);
    const auto projected            = point - h * axis_;
    const auto [foot, wall, inside] = Closest(projected, face);
    if (!wall) {
        return {};
    }
    if (face < 2) {
        return (inside ? projected : foot) + (face ? height_ : 0.) * axis_;
    }
    return foot + std::clamp(h, 0., height_) * axis_;
}

/**
 * @brief Classifies the transverse section and axial interval with a shared boundary band.
 * @param point World-space query.
 * @param accept Requested tolerance.
 * @param band Distance needed to separate roundoff from contact.
 * @return Resolved class and optional face, or no result inside the numerical guard.
 */
std::optional<ClassifiedPoint> SweepQuery::Locate(Point point, double accept, double band) const {
    const auto h                    = glm::dot(point - origin_, axis_);
    const auto projected            = point - h * axis_;
    const auto [foot, wall, inside] = Closest(projected, 0);
    if (!wall) {
        return {};
    }
    const auto   d    = glm::distance(foot, projected);
    const auto   top  = h > height_ * .5;
    const double cap  = std::hypot(inside ? 0. : d, top ? h - height_ : h);
    const double side = std::hypot(d, h - std::clamp(h, 0., height_));
    const auto   best = std::min(cap, side);
    if (!std::isfinite(best)) {
        return {};
    }
    if (best <= accept) {
        return ClassifiedPoint{PointClass::ON_BOUNDARY, cap <= side ? std::size_t(top) : wall};
    }
    if (best <= band) {
        return {};
    }
    return ClassifiedPoint{
        inside && h > 0. && h < height_ ? PointClass::INSIDE : PointClass::OUTSIDE, {}};
}

}
