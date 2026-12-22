/**
 * @file bounds.cc
 * @brief Computes tight model bounds by pruning positive-weight curve and tensor hulls.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body.h"
#include "ball-form.h"
#include "edge-bounds.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point   = glm::dvec3;
using Extents = std::pair<Point, Point>;

/**
 * @brief Tightens a model box from sampled corners and conservative projective hulls.
 */
class Enclosure {
public:

    /**
     * @brief Starts with the exact topological vertex box.
     * @param vertices Verified nonempty vertex positions.
     * @param tolerance Absolute error target.
     */
    Enclosure(std::span<const Point> vertices, double tolerance)
        : inner_{vertices.front(), vertices.front()}, tolerance_(tolerance) {
        for (const auto p : vertices) {
            Add(inner_, p);
        }
        outer_ = inner_;
    }

    /**
     * @brief Reads bounds after all active spans have converged.
     * @return Exterior box including the hulls of all terminal pieces.
     */
    [[nodiscard]] Extents Result() const noexcept {
        return outer_;
    }

    /**
     * @brief Includes both full circles of an analytic wall when supports are requested.
     * @param wall Positive linear radius law on an orthonormal frame.
     */
    void Include(const AxialForm& wall) noexcept {
        const auto y = glm::cross(wall.z_, wall.x_);
        Point      extent;
        for (int j = 0; j < 3; ++j) {
            extent[j] = std::hypot(wall.x_[j], y[j]);
        }
        for (unsigned i = 0; i < 2; ++i) {
            const auto center = wall.origin_ + i * wall.height_ * wall.z_;
            const auto offset = (i ? wall.end_radius_ : wall.radius_) * extent;
            Add(outer_, center - offset);
            Add(outer_, center + offset);
        }
    }

    /**
     * @brief Visits one curve without relying on parameter samples to find its extrema.
     * @param curve Positive-weight spline.
     * @param depth Subdivision depth.
     * @return True if all active hulls have been enclosed to the requested resolution.
     */
    bool Visit(const Curve& curve, unsigned depth = 0) {
        const auto controls = curve.Controls();
        if (!Charge(controls.size(), depth)) {
            return false;
        }
        if (Accept(controls, controls.size())) {
            return true;
        }
        auto pair = curve.Split(Cut(curve.Space()));
        return pair && Visit(pair->first, depth + 1) && Visit(pair->second, depth + 1);
    }

    /**
     * @brief Splits the most curved unresolved tensor direction, including interior extrema.
     * @param surface Exact tensor support.
     * @param depth Subdivision depth.
     * @return False if the remaining hull cannot be resolved within the bounded work.
     */
    bool Visit(const Surface& surface, unsigned depth = 0) {
        const auto* net = std::get_if<Tensor>(surface.Form());
        if (!net || !Charge(net->controls_.size(), depth)) {
            return false;
        }
        const auto  nx = net->basis_[0].Count();
        const auto& p  = net->controls_;
        if (Accept(p, nx)) {
            return true;
        }
        double bend[2]{};
        for (std::size_t i = 0; i < p.size(); ++i) {
            for (unsigned d = 0; d < 2; ++d) {
                const auto stride = d ? nx : 1;
                if ((d ? i / nx : i % nx) < 2) {
                    continue;
                }
                const auto delta =
                    Cartesian(p[i]) - 2. * Cartesian(p[i - stride]) + Cartesian(p[i - 2 * stride]);
                for (int k = 0; k < 3; ++k) {
                    if (active_[k]) {
                        bend[d] = std::max(bend[d], std::abs(delta[k]));
                    }
                }
            }
        }
        const unsigned d   = bend[1] > bend[0] ? 1 : 0;
        auto [left, right] = surface.Split(d, Cut(net->basis_[d]));
        return left && right && Visit(left, depth + 1) && Visit(right, depth + 1);
    }

private:

    /**
     * @brief Attained and enclosing boxes, unresolved components and remaining work.
     */
    Extents     inner_, outer_;
    glm::bvec3  active_{};
    double      tolerance_;
    std::size_t work_ = 8u << 20;

    /**
     * @brief Accounts for the total control count of the traversal.
     * @param count Size of the current hull.
     * @param depth Active stack depth.
     * @return Whether processing the next piece is safe.
     */
    bool Charge(std::size_t count, unsigned depth) noexcept {
        if (count > work_ || depth > 80) {
            return false;
        }
        work_ -= count;
        return true;
    }

    /**
     * @brief Inserts a finite point into a three-dimensional box.
     * @param box Destination.
     * @param p New position.
     */
    static void Add(Extents& box, const Point& p) noexcept {
        box.first  = glm::min(box.first, p);
        box.second = glm::max(box.second, p);
    }

    /**
     * @brief Converts a positive-weight homogeneous control to Cartesian coordinates.
     * @param p Weighted control.
     * @return Position.
     */
    static Point Cartesian(const glm::dvec4& p) noexcept {
        return Point(p) / p.w;
    }

    /**
     * @brief Prefers existing interior knots to arithmetic subdivision.
     * @param space Native clamped knot space.
     * @return Parameter at which to divide the piece.
     */
    static double Cut(const Basis& space) noexcept {
        const auto bounds = space.Range();
        const auto joint  = space.Knots()[space.Knots().size() / 2];
        return joint > bounds.x && joint < bounds.y ? joint : std::midpoint(bounds.x, bounds.y);
    }

    /**
     * @brief Prunes a hull only if its entire box is within the attained extrema plus tolerance.
     * @param p Positive-weight curve polygon or surface net.
     * @param width Number of entries in a control row.
     * @return True if no further subdivision is necessary.
     */
    bool Accept(std::span<const glm::dvec4> p, std::size_t width) noexcept {
        for (auto id : {std::size_t(0), width - 1, p.size() - width, p.size() - 1}) {
            Add(inner_, Cartesian(p[id]));
        }
        auto box = inner_;
        for (const auto& control : p) {
            Add(box, Cartesian(control));
        }
        for (int k = 0; k < 3; ++k) {
            active_[k] = inner_.first[k] - box.first[k] > tolerance_ ||
                         box.second[k] - inner_.second[k] > tolerance_;
        }
        if (active_[0] || active_[1] || active_[2]) {
            return false;
        }
        Add(outer_, box.first);
        Add(outer_, box.second);
        return true;
    }
};
}

/**
 * @brief Reuses the solid's projective hull refinement on a single edge.
 * @param body Retained solid.
 * @param edge Edge index.
 * @return World bounds when the curve can be enclosed.
 */
std::optional<Extents> Detail::EdgeBounds(const Body& body, std::size_t edge) {
    const auto ends = body.EdgeVertices(edge);
    if (!ends) {
        return {};
    }
    const auto&      shell = body.Shell();
    const std::array vertices{shell.vertices_[ends->x], shell.vertices_[ends->y]};
    Enclosure        box(vertices, 1.e-9);
    if (const auto& g = shell.geometry_; g && g->curves_[edge] && !box.Visit(*g->curves_[edge])) {
        return {};
    }
    return box.Result();
}

/**
 * @brief Encloses the complete body, including curved extrema between topological vertices.
 * @param tolerance Maximum control-hull excess on any axis.
 * @param includeSupports Include the natural boundary even for ruled supports.
 * @return World bounds or no result on a failed refinement.
 */
std::optional<Extents> Body::Bounds(double tolerance, bool includeSupports) const {
    if (!*this || !(tolerance > 0. && std::isfinite(tolerance))) {
        return {};
    }
    const auto& shell = Shell();
    if (shell.geometry_ && shell.geometry_->ball_) {
        /*
         * An affine image of a sphere reaches the two extrema of each
         * coordinate at the corresponding normalized matrix row.
         */
        const auto&      form = *shell.geometry_->ball_;
        const auto&      map  = form.place_;
        const glm::dvec3 center(map * glm::dvec4(form.center_, 1.));
        glm::dvec3       span;
        for (int i = 0; i < 3; ++i) {
            span[i] = form.radius_ * glm::length(glm::dvec3(map[0][i], map[1][i], map[2][i]));
        }
        return Extents{center - span, center + span};
    }
    Enclosure box(shell.vertices_, tolerance);
    if (const auto& g = shell.geometry_) {
        for (const auto& curve : g->curves_) {
            if (curve && !box.Visit(*curve)) {
                return {};
            }
        }
        for (const auto& surface : g->surfaces_) {
            const auto* net = std::get_if<Tensor>(surface.Form());
            if (!net) {
                if (includeSupports && surface.LinearSupport()) {
                    box.Include(*surface.LinearSupport());
                }
                continue;
            }

            /*
             * Along a single straight ruling the extrema are at its endpoints.
             * With tolerant trims the actual boundary is the shared curve, which
             * can differ slightly from the end of the untrimmed support.
             */
            if (!includeSupports && (net->basis_[0].Count() == 2 || net->basis_[1].Count() == 2)) {
                continue;
            }
            if (!box.Visit(surface)) {
                return {};
            }
        }
    }
    return box.Result();
}

}
