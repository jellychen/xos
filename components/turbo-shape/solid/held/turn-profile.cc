/**
 * @file turn-profile.cc
 * @brief Checks rotational sheets in a common meridian chart before allocating the walls.
 * @details Adapted from SolidCraft surfaces.rs and SMLib rotational sweeps. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "turn-profile.h"
#include "solid/affine/orthogonal.h"
#include "solid/construct/sheet-boundary.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/runtime/work-scope.h"
#include "solid/sketch/frame.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace XOS::TS::Solid::Detail {
namespace {
using Path             = std::vector<glm::dvec2>;
constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Proves that a positive-weight generator stays on its chosen side of the axis.
 * @param curve Clamped spatial curve.
 * @param center Axis base.
 * @param radial Unit direction toward the selected half-plane.
 * @param margin Resolution of projected points.
 * @param depth Remaining bisections for a straddling control hull.
 * @return True if no interior point can touch or cross the axis.
 */
bool OneSide(
    const Curve& curve,
    glm::dvec3   center,
    glm::dvec3   radial,
    double       margin,
    unsigned     depth) {
    const auto distance = [&](glm::dvec4 pole) {
        return glm::dot(glm::dvec3(pole) / pole.w - center, radial);
    };
    const auto poles = curve.Controls();
    bool       clear = true;
    for (std::size_t i = 0; i < poles.size(); ++i) {
        const auto d = distance(poles[i]);
        if (i == 0 || i + 1 == poles.size()) {
            if (!(d >= -margin)) {
                return false;
            }
        } else if (!(d > margin)) {
            clear = false;
        }
    }
    if (clear) {
        return poles.size() > 2 ||
               std::max(distance(poles.front()), distance(poles.back())) > margin;
    }
    if (!depth || WorkScope::Cancelled()) {
        return false;
    }
    const auto range = curve.Space().Range();
    const auto parts = curve.Split(std::midpoint(range.x, range.y));
    return parts && distance(parts->first.Controls().back()) > margin &&
           OneSide(parts->first, center, radial, margin, depth - 1) &&
           OneSide(parts->second, center, radial, margin, depth - 1);
}

/**
 * @brief Computes the signed area after subtracting a local origin.
 * @param path Connected chain closed implicitly, including the axial interval between two poles.
 * @return Twice the oriented area.
 */
double Area(const Path& path) noexcept {
    double sum = 0.;
    for (std::size_t i = 2; i < path.size(); ++i) {
        const auto a = path[i - 1] - path.front(), b = path[i] - path.front();
        sum += a.x * b.y - a.y * b.x;
    }
    return sum;
}

/**
 * @brief Classifies a nonaxial witness against a disjoint simple meridian polygon.
 * @param path Closed meridian or a pole-to-pole profile closed on the axis.
 * @param p Witness strictly clear of the actual swept rim.
 * @return True for an odd number of crossings toward increasing radius.
 */
bool Contains(const Path& path, glm::dvec2 p) noexcept {
    bool inside = false;
    auto last   = path.back();
    for (const auto next : path) {
        if ((last.x > p.x) != (next.x > p.x) &&
            p.y < last.y + (next.y - last.y) * ((p.x - last.x) / (next.x - last.x))) {
            inside = !inside;
        }
        last = next;
    }
    return inside;
}

/**
 * @brief Assigns one region per closed shell after the projected curves are proven disjoint.
 * @param profile Pending meridians and angular flags.
 * @param paths Folded paths with nonnegative radii.
 * @param sweep Signed travel in radians.
 * @return True for an unambiguous nonzero area and acyclic nesting.
 */
bool Regions(TurnProfile& profile, const SweepProfile::Paths& paths, double sweep) {
    auto&                 chains = profile.meridians_;
    std::vector<unsigned> closed;
    std::vector<double>   areas(paths.size());
    for (unsigned i = 0; i < paths.size(); ++i) {
        auto& chain     = chains[i];
        chain.reversed_ = sweep > 0.;
        if (chain.closed_) {
            chain.inside_ = profile.regions_++;
            closed.push_back(i);
            areas[i] = Area(paths[i]);
            if (!(std::abs(areas[i]) > profile.rounding_ * profile.rounding_)) {
                return false;
            }
        }
    }
    if (closed.empty()) {
        return true;
    }
    for (unsigned i = 0; i < paths.size(); ++i) {
        if (WorkScope::Cancelled()) {
            return false;
        }
        auto&      chain  = chains[i];
        double     parent = std::numeric_limits<double>::infinity();
        const auto p      = *std::max_element(
            paths[i].begin(), paths[i].end(), [](auto a, auto b) { return a.y < b.y; });
        for (const auto other : closed) {
            if (i == other || !Contains(paths[other], p)) {
                continue;
            }
            const double size = std::abs(areas[other]);
            if (chain.closed_ && !(size > std::abs(areas[i]))) {
                return false;
            }
            chain.cavity_ = !chain.cavity_;
            if (size < parent) {
                chain.outside_ = chains[other].inside_;
                parent         = size;
            }
        }
        if (chain.closed_) {
            const bool ccw  = (areas[i] > 0.) != chain.negative_;
            chain.reversed_ = ((sweep > 0.) == ccw) != chain.cavity_;
        }
    }
    return true;
}
}

/**
 * @brief Validates sketch geometry, the angular interval and separation of all swept shells.
 * @param plane Sketch frame.
 * @param chains Source chains.
 * @param axisOrigin Point on the sketch axis.
 * @param axisDir Nonzero direction of the sketch axis.
 * @param start Initial angle in radians.
 * @param sweep Signed sweep in radians.
 * @return True when only terminal points can collapse and no swept walls touch.
 */
bool TurnProfile::Read(
    const PlaneForm&             plane,
    std::span<const SketchChain> chains,
    glm::dvec2                   axisOrigin,
    glm::dvec2                   axisDir,
    double                       start,
    double                       sweep) {
    const auto length = glm::length(axisDir);
    if (!(length > 0. && std::isfinite(length) && std::abs(start) <= kTurn &&
          std::abs(sweep) >= 1.e-6 && std::abs(sweep) <= kTurn + 1.e-9)) {
        return false;
    }
    const auto d = axisDir / length;
    origin_      = PlanePoint(plane, axisOrigin);
    axis_        = plane.du_ * d.x + plane.dv_ * d.y;
    if (!Finite(origin_) || !Unitize(axis_) || !sketch_.Read(plane, chains)) {
        return false;
    }
    degrees_ = std::min(kTurn, std::abs(sweep)) * 180. / std::numbers::pi;
    full_    = degrees_ >= 359.99999;
    if (full_) {
        degrees_ = 360.;
    } else if (degrees_ > 359.99) {
        /*
         * The reference quadratic circle closes its last pole in this interval
         * while the primitive still requests two distinct terminal meridians.
         */
        return false;
    }

    /*
     * For a partial turn, an open wire is made from independently owned
     * edges. The shared input endpoint would join two original vertices.
     * SmSweepStitchCallback::SelectTopologyToKeep rejects this collision.
     * Full turns follow the separate surface-and-stitch branch.
     */
    if (!full_) {
        for (std::size_t i = 0; i < chains.size(); ++i) {
            if (sketch_.open_[i] && chains[i].size() > 1) {
                return false;
            }
        }
    }

    auto& chart  = sketch_.chart_;
    auto  radial = glm::cross(PlaneNormal(plane), axis_);
    if (!Unitize(radial)) {
        return false;
    }
    chart.frame_    = {origin_, axis_, radial};
    const auto span = glm::distance(chart.low_, chart.high_);
    const auto scale =
        std::max({glm::length(chart.low_), glm::length(chart.high_), glm::length(origin_)});
    rounding_                      = 64. * std::numeric_limits<double>::epsilon() * (1. + scale);
    const auto          resolution = rounding_ + sketch_.residual_;
    SweepProfile::Paths paths;
    if (!(span > resolution) || (!sketch_.Check(span / 1024., resolution, &paths) &&
                                 !sketch_.Check(span / 65536., resolution, &paths))) {
        return false;
    }
    const auto middle = .5 * (chart.low_ + chart.high_);
    center_           = origin_ + glm::dot(middle - origin_, axis_) * axis_;
    meridians_.reserve(paths.size());
    bool left = false, right = false;
    for (unsigned i = 0; i < paths.size(); ++i) {
        auto&      path = paths[i];
        const auto far  = std::max_element(
            path.begin(), path.end(), [](auto a, auto b) { return std::abs(a.y) < std::abs(b.y); });
        if (far == path.end() || !(std::abs(far->y) >= 1.e-7) || WorkScope::Cancelled()) {
            return false;
        }
        const bool negative = far->y < 0.;
        left |= negative;
        right |= !negative;
        const bool open = sketch_.open_[i];
        for (std::size_t j = 0; j < path.size(); ++j) {
            auto& y = path[j].y;
            if (negative) {
                y = -y;
            }
            if (y <= rounding_) {
                if (!open || (j != 0 && j + 1 != path.size()) || y < -rounding_) {
                    return false;
                }
                y = 0.;
            }
        }
        const bool first = path.front().y == 0., last = path.back().y == 0.;
        for (const auto& part : sketch_.chains_[i]) {
            const auto& curve = sketch_.curves_[part.first];
            if (!OneSide(curve, origin_, negative ? -radial : radial, rounding_, 20)) {
                return false;
            }
            for (const auto pole : curve.Controls()) {
                const auto p = glm::dvec3(pole) / pole.w - origin_;
                radius_      = std::max(radius_, glm::length(glm::cross(axis_, p)));
            }
        }
        meridians_.push_back({negative, first, last, full_ && (!open || (first && last)), false});
    }
    /*
     * A negative-side chain turns about the opposite directed axis. Only
     * overlapping angular sectors need separation in the folded meridian chart.
     */
    const auto offset = std::abs(std::remainder(std::numbers::pi - 2. * start - sweep, kTurn));
    if (left && right && offset <= std::abs(sweep) + 1.e-12) {
        const double margin = sketch_.limit_;
        if (!sketch_.Separate(paths, sketch_.uncertainty_)) {
            return false;
        }
        sketch_.limit_ = std::min(margin, sketch_.limit_);
    }
    return radius_ > resolution && Regions(*this, paths, sweep);
}

}
