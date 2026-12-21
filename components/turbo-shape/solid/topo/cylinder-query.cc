/**
 * @file cylinder-query.cc
 * @brief Reads exact cylinder charts and bounds the axial reach of their spatial edge curves.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body.h"

#include "solid/surface/revolved-patch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point   = glm::dvec3;
using Polygon = std::span<const glm::dvec4>;

/**
 * @brief Resolves both tagged walls and circular rows from general spline imports.
 * @param surface Source chart.
 * @return Verified cylinder in model coordinates.
 */
std::optional<AxialForm> CylinderOf(const Surface& surface) noexcept {
    if (const auto* axis = surface.CylinderSupport()) {
        return *axis;
    }
    return Detail::SplineCylinder(surface);
}

/**
 * @brief Evaluates the local frame at the midpoint of a bounded cylinder chart.
 * @param surface Tagged rational cylinder chart.
 * @return Position and derivatives, empty on failure.
 */
std::optional<SurfaceJet> Midpoint(const Surface& surface) noexcept {
    const auto& range = surface.Domain().range_;
    if (!range[0] || !range[1]) {
        return {};
    }
    return surface.Jet(
        std::midpoint(range[0]->x, range[0]->y), std::midpoint(range[1]->x, range[1]->y), 1);
}

/**
 * @brief One pending homogeneous Bezier span, bounded by the supported degree of sixteen.
 */
struct Piece {
    /**
     * @brief Controls in increasing parameter order and depth below the original span.
     */
    std::array<glm::dvec4, 17> controls_{};
    unsigned                   depth_ = 0;
};

/**
 * @brief Tracks achieved axial heights, pruning complete control hulls before subdivision.
 */
class HeightBounds {
public:

    /**
     * @brief Borrows a normalized analytic cylinder during one query.
     * @param axis Cylinder frame with unit Z.
     * @param tolerance Positive model-space error.
     */
    HeightBounds(const AxialForm& axis, double tolerance) : axis_(axis), tolerance_(tolerance) {
    }

    /**
     * @brief Includes a point known to lie on an edge.
     * @param point Attained world position.
     * @return False on a nonfinite height.
     */
    bool Include(const Point& point) noexcept {
        const double value = glm::dot(point - axis_.origin_, axis_.z_);
        if (!std::isfinite(value)) {
            return false;
        }
        result_.range_.x = std::min(result_.range_.x, value);
        result_.range_.y = std::max(result_.range_.y, value);
        return true;
    }

    /**
     * @brief Refines a rational edge only if its control heights leave the attained range.
     * @param curve Bounded positive-weight edge.
     * @return False for an invalid spline or a nonfinite projection.
     */
    bool Refine(const Curve& curve) {
        const auto extra = Excess(curve.Controls());
        if (!std::isfinite(extra)) {
            return false;
        }
        if (extra <= tolerance_) {
            return true;
        }
        const auto pieces = curve.BezierPieces();
        if (pieces.empty()) {
            return false;
        }
        for (const auto& piece : pieces) {
            const auto row = piece.Controls();
            if (!Include(Point(row.front()) / row.front().w) ||
                !Include(Point(row.back()) / row.back().w)) {
                return false;
            }
        }
        std::size_t remaining = 1u << 14;
        for (auto i = pieces.size(); i > 0; --i) {
            if (!Tighten(pieces[i - 1].Controls(), remaining)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Rejects cylinder walls with no axial extent.
     * @return Attained interval and certification state, or no result.
     */
    std::optional<AxialExtent> Result() const noexcept {
        if (result_.range_.x < result_.range_.y) {
            return result_;
        }
        return {};
    }

private:

    /**
     * @brief Bounds the remaining excursion using positivity of the projective weights.
     * @param row Homogeneous controls of a complete spline or a Bezier piece.
     * @return Maximum possible excess over the achieved range, infinity on bad data.
     */
    double Excess(Polygon row) const noexcept {
        double extra = 0.;
        for (const auto p : row) {
            if (!(p.w > 0.)) {
                return kInfinity;
            }
            const auto height = glm::dot(Point(p) / p.w - axis_.origin_, axis_.z_);
            if (!std::isfinite(height)) {
                return kInfinity;
            }
            extra = std::max({extra, result_.range_.x - height, height - result_.range_.y});
        }
        return extra;
    }

    /**
     * @brief Halves unresolved pieces in projective coordinates, largest excursion first.
     * @param row One positive-weight Bezier span.
     * @param remaining Shared split budget for this edge.
     * @return False on bad arithmetic. Budget exhaustion clears the certification flag.
     */
    bool Tighten(Polygon row, std::size_t& remaining) {
        if (row.size() < 2 || row.size() > 17) {
            return false;
        }
        if (Excess(row) <= tolerance_) {
            return true;
        }

        /*
         * The common circular rim and line cases return before allocating a stack.
         * Only the active prefix is touched during de Casteljau subdivision.
         */
        const auto count = row.size();
        auto&      first = pending_.emplace_back();
        std::ranges::copy(row, first.controls_.begin());
        while (!pending_.empty()) {
            auto current = pending_.back();
            pending_.pop_back();
            auto         work = std::span(current.controls_).first(count);
            const double over = Excess(work);
            if (!std::isfinite(over)) {
                return false;
            }
            if (over <= tolerance_) {
                continue;
            }
            if (current.depth_ >= 52 || !remaining) {
                result_.within_tolerance_ = false;
                continue;
            }
            --remaining;
            Piece left, right;
            left.depth_ = right.depth_ = current.depth_ + 1;
            for (std::size_t n = count; n; --n) {
                left.controls_[count - n] = work[0];
                right.controls_[n - 1]    = work[n - 1];
                for (std::size_t j = 1; j < n; ++j) {
                    work[j - 1] = .5 * work[j - 1] + .5 * work[j];
                }
            }
            if (!(work[0].w > 0.) || !Include(Point(work[0]) / work[0].w)) {
                return false;
            }
            const auto a = Excess(std::span(left.controls_).first(count));
            const auto b = Excess(std::span(right.controls_).first(count));
            if (!std::isfinite(a) || !std::isfinite(b)) {
                return false;
            }
            if (std::min(a, b) > tolerance_) {
                pending_.push_back(a >= b ? right : left);
            }
            if (std::max(a, b) > tolerance_) {
                pending_.push_back(a >= b ? left : right);
            }
        }
        return true;
    }

    /**
     * @brief Shared axis, error bound, extrema reached and scratch for unresolved pieces.
     */
    static constexpr double kInfinity = std::numeric_limits<double>::infinity();
    const AxialForm&        axis_;
    double                  tolerance_;
    AxialExtent             result_{
                    {kInfinity, -kInfinity},
        true
    };
    std::vector<Piece> pending_;
};
}

/**
 * @brief Compares the chart's midpoint derivatives with the cylinder axis.
 * @param face Face in this snapshot.
 * @return Whether V turns around the axis, or no value for an unreadable cylinder.
 */
std::optional<bool> Body::CylinderAngleInV(std::size_t face) const noexcept {
    const auto& shell = Shell();
    if (!shell.geometry_ || face >= shell.faces_.size()) {
        return {};
    }
    const auto& surface = shell.geometry_->surfaces_[face];
    const auto  support = CylinderOf(surface);
    if (!support) {
        return {};
    }
    const auto axis = support->z_;
    if (const auto jet = Midpoint(surface)) {
        const auto u = glm::dot(jet->du_, axis), v = glm::dot(jet->dv_, axis);
        const auto a = glm::length(jet->du_ - u * axis), b = glm::length(jet->dv_ - v * axis);
        if (std::isfinite(u) && std::isfinite(v) && std::isfinite(a) && std::isfinite(b)) {
            if (std::abs(u) > a && b > std::abs(v)) {
                return true;
            }
            if (std::abs(v) > b && a > std::abs(u)) {
                return false;
            }
        }
    }

    /*
     * If the differential is inconclusive, read the dominant parameter
     * span of each straight generator from its directed trim.
     */
    glm::dvec2 reach{};
    for (const auto& use : FaceEdges(face)) {
        const auto d =
            shell.vertices_[shell.uses_[use.next_].vertex_] - shell.vertices_[use.vertex_];
        const auto h = glm::dot(d, axis);
        if (std::abs(h) > 1e-6 && glm::length(d - h * axis) <= 1e-6) {
            const auto i     = std::size_t(&use - shell.uses_.data());
            const auto start = shell.TrimPoint(i, 0.), end = shell.TrimPoint(i, 1.);
            if (!start || !end) {
                return {};
            }
            reach = glm::max(reach, glm::abs(*end - *start));
        }
    }
    return reach.x > reach.y;
}

/**
 * @brief Measures each boundary edge only in the direction relevant to the cylinder.
 * @param face Cylinder wall index.
 * @param tolerance Positive world-space tolerance.
 * @return Range and subdivision status, empty for noncylinders or invalid input.
 */
std::optional<AxialExtent> Body::CylinderAxialExtent(std::size_t face, double tolerance) const {
    const auto& shell = Shell();
    if (!shell.geometry_ || face >= shell.faces_.size() ||
        !(std::isfinite(tolerance) && tolerance > 0.)) {
        return {};
    }
    const auto& geometry = *shell.geometry_;
    const auto  support  = CylinderOf(geometry.surfaces_[face]);
    if (!support) {
        return {};
    }
    HeightBounds bounds(*support, tolerance);
    const auto   edges = FaceEdges(face);
    for (const auto& use : edges) {
        const auto& curve = geometry.curves_[use.edge_];
        if (curve) {
            const auto controls = curve->Controls();
            for (const auto h : {controls.front(), controls.back()}) {
                if (!(h.w > 0.) || !bounds.Include(Point(h) / h.w)) {
                    return {};
                }
            }
        } else if (
            !bounds.Include(shell.vertices_[use.vertex_]) ||
            !bounds.Include(shell.vertices_[shell.uses_[use.next_].vertex_])) {
            return {};
        }
    }
    for (const auto& use : edges) {
        const auto& curve = geometry.curves_[use.edge_];
        if (curve && !bounds.Refine(*curve)) {
            return {};
        }
    }
    return bounds.Result();
}

/**
 * @brief Identifies an interior bore by comparing its outward normal with the radial vector.
 * @param face Cylinder wall index.
 * @param tolerance Positive error bound for the axial range.
 * @return Complete cylinder pick or failure without an unverified extent.
 */
std::optional<CylinderFace> Body::ExactCylinderFace(std::size_t face, double tolerance) const {
    const auto extent = CylinderAxialExtent(face, tolerance);
    if (!extent || !extent->within_tolerance_) {
        return {};
    }
    const auto& g       = *Shell().geometry_;
    const auto& surface = g.surfaces_[face];
    const auto  support = *CylinderOf(surface);
    const auto  jet     = Midpoint(surface);
    const auto  normal  = jet ? jet->Normal() : std::nullopt;
    if (!normal) {
        return {};
    }
    const auto delta  = jet->point_ - support.origin_;
    const auto radial = delta - support.z_ * glm::dot(delta, support.z_);
    const auto inward = glm::dot(g.reversed_[face] ? -*normal : *normal, radial) < 0.;
    return CylinderFace{support.origin_, support.z_, support.radius_, extent->range_, inward};
}

}
