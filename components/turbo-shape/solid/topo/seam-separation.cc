/**
 * @file seam-separation.cc
 * @brief Certifies separation on opposite sides of a possibly nonplanar tensor seam.
 */
#include "skin-separation.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;

/**
 * @brief Views the control grid in coordinates along and inward from the shared edge.
 */
struct Strip {
    /**
     * @brief Validated tensor and natural side index in the source trim table.
     */
    const Tensor& net_;
    unsigned      side_;

    /**
     * @brief Counts control points of the seam.
     * @return Size in the longitudinal direction.
     */
    std::size_t Width() const noexcept {
        return net_.basis_[side_ < 2 ? 0 : 1].Count();
    }

    /**
     * @brief Counts control rows entering the face.
     * @return Size in the transverse direction.
     */
    std::size_t Height() const noexcept {
        return net_.basis_[side_ < 2 ? 1 : 0].Count();
    }

    /**
     * @brief Reads an unweighted control with the seam at row zero.
     * @param i Station along the shared edge.
     * @param j Row distance from the seam.
     * @return Cartesian control point.
     */
    Point At(std::size_t i, std::size_t j) const noexcept {
        const auto row = side_ % 2 ? Height() - 1 - j : j;
        const auto k   = side_ < 2 ? row * Width() + i : i * Height() + row;
        return Point(net_.controls_[k]);
    }
};

/**
 * @brief Computes a knot difference as an exact pair of doubles with FastTwoSum.
 * @param end Last knot.
 * @param start First knot.
 * @return Rounded difference and the roundoff left over from subtracting the knots.
 */
glm::dvec2 IntervalWidth(double end, double start) {
    double a = end, b = -start;
    if (std::abs(b) > std::abs(a)) {
        std::swap(a, b);
    }
    const auto width = a + b;
    return {width, b - (width - a)};
}

/**
 * @brief Checks an exact affine relation between two intervals by comparing products.
 * @details Ratios use exact differences and products with their FMA remainders.
 * The magnitude bounds exclude overflow and underflow of both product parts.
 * @param step Knot interval as an exact pair.
 * @param span Full parameter range of the other strip as an exact pair.
 * @return Product as a nonoverlapping pair or no value if equality cannot be proved.
 */
std::optional<glm::dvec2> ScaledWidth(glm::dvec2 step, glm::dvec2 span) {
    if (step.x == 0.) {
        return glm::dvec2{};
    }
    if (step.y != 0. || span.y != 0. || !(step.x >= 1.e-100 && step.x <= 1.e100) ||
        !(span.x >= 1.e-100 && span.x <= 1.e100)) {
        return {};
    }
    const auto product = step.x * span.x;
    return glm::dvec2{product, std::fma(step.x, span.x, -product)};
}

/**
 * @brief Bounds two complete unit-weight rims directly when their spatial edge has a distinct fit.
 * @details Proportional knot increments give the same nonnegative partition of unity, even
 * after reversal. The maximum paired control distance thus bounds the entire seam.
 * The caller has verified unit weights on both complete tensor grids.
 * @param a First oriented strip.
 * @param b Second oriented strip.
 * @param first Certified spatial-edge map for the first strip.
 * @param second Certified spatial-edge map for the second strip.
 * @param epsilon Unchanged separation resolution.
 * @return True only for a common basis with all corresponding controls inside tolerance.
 */
bool SameRim(
    const Strip&        a,
    const Strip&        b,
    const ParameterMap& first,
    const ParameterMap& second,
    double              epsilon) {
    const auto& x     = a.net_.basis_[a.side_ < 2 ? 0 : 1];
    const auto& y     = b.net_.basis_[b.side_ < 2 ? 0 : 1];
    const auto  count = x.Count();
    if (!first || !second || !std::isfinite(first.gap_ + second.gap_) || count != y.Count() ||
        x.Degree() != y.Degree() || !a.net_.basis_[a.side_ < 2 ? 1 : 0].IsClamped() ||
        !b.net_.basis_[b.side_ < 2 ? 1 : 0].IsClamped()) {
        return false;
    }
    const auto kx = x.Knots(), ky = y.Knots();
    const auto dx   = IntervalWidth(x.Range().y, x.Range().x);
    const auto dy   = IntervalWidth(y.Range().y, y.Range().x);
    const bool flip = (first.nodes_.back().y < first.nodes_.front().y) !=
                      (second.nodes_.back().y < second.nodes_.front().y);
    for (std::size_t i = 1; i < kx.size(); ++i) {
        const auto j = flip ? ky.size() - i : i;
        const auto u = ScaledWidth(IntervalWidth(kx[i], kx[i - 1]), dy);
        const auto v = ScaledWidth(IntervalWidth(ky[j], ky[j - 1]), dx);
        if (!u || !v || *u != *v) {
            return false;
        }
    }
    const auto bound = epsilon * (1. - 16. * std::numeric_limits<double>::epsilon());
    for (std::size_t i = 0; i < count; ++i) {
        if (!(glm::distance(a.At(i, 0), b.At(flip ? count - 1 - i : i, 0)) <= bound)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Tests a full control hull against every tangent of the common curve.
 * @details At fixed longitudinal parameter, displacement from the rim is a positive sum
 * of control differences from row zero. The derivative of the rim is a positive sum of
 * successive differences. A fixed sign for all pairs therefore separates the projected
 * interior from all rim secants, including those that turn in space.
 * @param strip Patch directed inwards.
 * @param seam Common rim in increasing native order.
 * @param normal Projection normal with sign selected by the side.
 * @param epsilon Position resolution.
 * @param work Remaining pair comparisons.
 * @return True only for strict one-sided displacement at every interior parameter.
 */
bool OneSide(
    const Strip& strip,
    const Strip& seam,
    Point        normal,
    double       epsilon,
    std::size_t& work) {
    const auto count = strip.net_.controls_.size() - strip.Width();
    if (!count || seam.Width() - 1 > work / count) {
        return false;
    }
    work -= count * (seam.Width() - 1);
    for (std::size_t i = 1; i < seam.Width(); ++i) {
        if (WorkScope::Cancelled()) {
            return false;
        }
        const auto test   = glm::cross(normal, seam.At(i, 0) - seam.At(i - 1, 0));
        const auto length = glm::length(test);
        if (!(length > epsilon)) {
            return false;
        }
        const auto axis = test / length;
        for (std::size_t x = 0; x < strip.Width(); ++x) {
            const auto p = strip.At(x, 0);
            for (std::size_t y = 1; y < strip.Height(); ++y) {
                if (!(glm::dot(axis, strip.At(x, y) - p) > epsilon)) {
                    return false;
                }
            }
        }
    }
    return true;
}

/**
 * @brief Certifies contact with a bounded planar trim even if the patch crosses its infinite plane.
 * @details A convex rational Bezier arc has tangents in the cone of its polygon chords.
 * All other trims must be on the material side of each chord. Every transverse displacement
 * of the polynomial chart must go outward by more than half its length in every such direction.
 * Thus a contact is within twice the certified gap of the natural side, and within three
 * times that gap of the spatial edge, inside the existing edge tolerance.
 * @param shell Checked incidence and trim maps.
 * @param face Polynomial chart sharing one full natural side.
 * @param plane Bounded planar neighbor.
 * @param epsilon Absolute numerical resolution.
 * @param work Remaining control comparisons.
 * @return True only for contact confined to the certified common seam.
 */
bool OutsideTrim(
    const Boundary& shell,
    unsigned        face,
    unsigned        plane,
    double          epsilon,
    std::size_t&    work) {
    const auto& g    = *shell.geometry_;
    const auto* net  = std::get_if<Tensor>(g.surfaces_[face].Form());
    const auto& deck = shell.faces_[plane];
    if (!net || !std::get_if<PlaneForm>(g.surfaces_[plane].Form()) || g.Band(face) ||
        deck.size_ != 1) {
        return false;
    }
    const auto& rim   = shell.loops_[deck.first_];
    const auto& patch = shell.loops_[shell.faces_[face].first_];
    if (patch.size_ != 4 || net->controls_.size() > work) {
        return false;
    }
    unsigned sides = 0, shared = 0;
    for (unsigned i = patch.first_; i < patch.first_ + 4; ++i) {
        if (g.sides_[i] >= 4) {
            return false;
        }
        sides |= 1u << g.sides_[i];
        const auto j = shell.uses_[i].twin_;
        if (shell.uses_[j].loop_ == deck.first_) {
            if (shared) {
                return false;
            }
            shared = j + 1;
        }
    }
    if (!shared || sides != 15) {
        return false;
    }
    work -= net->controls_.size();
    if (!std::ranges::all_of(net->controls_, [](const auto& p) { return p.w == 1.; })) {
        return false;
    }
    const auto  joint = shared - 1;
    const auto& use   = shell.uses_[joint];
    const auto& edge  = g.curves_[use.edge_];
    const auto  gap   = g.maps_[use.twin_].gap_;
    if (!edge || edge->Controls().size() != edge->Space().Degree() + 1 ||
        !(3. * gap <= g.tolerances_[use.edge_])) {
        return false;
    }
    const Strip strip{*net, g.sides_[use.twin_]};
    const auto  normal   = glm::cross(deck.plane_.du_, deck.plane_.dv_);
    const auto  controls = edge->Controls();
    const bool  forward  = shell.edges_[use.edge_].x == joint;
    const auto  at       = [&](std::size_t k) {
        const auto& p = controls[forward ? k : controls.size() - 1 - k];
        return Point(p) / p.w;
    };
    const auto chord = at(controls.size() - 1) - at(0);
    for (std::size_t k = 1; k < controls.size(); ++k) {
        if (WorkScope::Cancelled() || net->controls_.size() > work) {
            return false;
        }
        work -= net->controls_.size();
        const auto start   = at(k - 1);
        const auto tangent = at(k) - start;
        const auto length  = glm::length(tangent);
        if (!(length > epsilon && glm::dot(tangent, chord) > epsilon * length)) {
            return false;
        }
        const auto left   = glm::normalize(glm::cross(normal, tangent));
        const auto inside = [&](Point p) { return glm::dot(left, p - start) >= -epsilon; };
        for (unsigned j = rim.first_; j < rim.first_ + rim.size_; ++j) {
            const auto& u    = shell.uses_[j];
            const auto& c    = g.curves_[u.edge_];
            const auto  cost = c ? c->Controls().size() + 1 : 1;
            if (cost > work || !inside(shell.vertices_[u.vertex_])) {
                return false;
            }
            work -= cost;
            if (c) {
                for (const auto p : c->Controls()) {
                    if (!(p.w > 0.) || !inside(Point(p) / p.w)) {
                        return false;
                    }
                }
            }
        }
        for (std::size_t x = 0; x < strip.Width(); ++x) {
            const auto base = strip.At(x, 0);
            for (std::size_t y = 1; y < strip.Height(); ++y) {
                const auto d = strip.At(x, y) - base;
                if (!(glm::dot(left, d) < -.5 * glm::length(d) - epsilon)) {
                    return false;
                }
            }
        }
    }
    return true;
}
}

/**
 * @brief Uses a common projected tangent cone only for a certified, complete seam.
 * @param shell Closed oriented topology and checked spatial edge maps.
 * @param first First tensor face.
 * @param second Its neighbor across one full isoparametric boundary.
 * @param epsilon Model-space resolution.
 * @param work Remaining comparison budget.
 * @return True when only the bound seam can be shared.
 */
bool SeparateSeam(
    const Boundary& shell,
    unsigned        first,
    unsigned        second,
    double          epsilon,
    std::size_t&    work) {
    const auto& g = *shell.geometry_;
    const auto* a = std::get_if<Tensor>(g.surfaces_[first].Form());
    const auto* b = std::get_if<Tensor>(g.surfaces_[second].Form());
    if (bool(a) != bool(b)) {
        return a ? OutsideTrim(shell, first, second, epsilon, work)
                 : OutsideTrim(shell, second, first, epsilon, work);
    }
    if (!a || !b || g.Band(first) || g.Band(second)) {
        return false;
    }
    const auto& loop  = shell.loops_[shell.faces_[first].first_];
    const auto& other = shell.loops_[shell.faces_[second].first_];
    if (loop.size_ != 4 || other.size_ != 4) {
        return false;
    }
    for (unsigned i = loop.first_; i < loop.first_ + loop.size_; ++i) {
        const auto j = shell.uses_[i].twin_;
        if (shell.uses_[j].loop_ != shell.faces_[second].first_) {
            continue;
        }
        const auto polynomial = [&](const Tensor& net, const Loop& ring) {
            if (net.controls_.size() > work) {
                return false;
            }
            work -= net.controls_.size();
            unsigned used = 0;
            for (unsigned k = ring.first_; k < ring.first_ + 4; ++k) {
                if (g.sides_[k] >= 4) {
                    return false;
                }
                used |= 1u << g.sides_[k];
            }
            return used == 15 &&
                   std::ranges::all_of(net.controls_, [](const auto& p) { return p.w == 1.; });
        };
        if (!polynomial(*a, loop) || !polynomial(*b, other)) {
            return false;
        }
        const Strip left{*a, g.sides_[i]}, right{*b, g.sides_[j]};
        if (!(g.maps_[i].gap_ + g.maps_[j].gap_ <= epsilon) &&
            !SameRim(left, right, g.maps_[i], g.maps_[j], epsilon)) {
            return false;
        }
        const auto chord  = left.At(left.Width() - 1, 0) - left.At(0, 0);
        const auto across = [](const Strip& s) {
            const auto x = s.Width() - 1, y = s.Height() - 1;
            return (s.At(0, y) - s.At(0, 0)) + (s.At(x, y) - s.At(x, 0));
        };
        const auto normal = glm::normalize(glm::cross(chord, across(left) - across(right)));
        return OneSide(left, left, normal, epsilon, work) &&
               OneSide(right, left, -normal, epsilon, work);
    }
    return false;
}
}
