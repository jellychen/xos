/**
 * @file overlay.cc
 * @brief Resolves polygon crossings, common intervals and one-sided material transitions.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "overlay.h"
#include "solid/construct/planar-predicates.h"
#include "solid/split/contours.h"

#include <algorithm>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec2;

/**
 * @brief Per-plane complexity bounds for pairwise segment work and node storage.
 */
constexpr std::size_t kMaxNodes = 16384;

/**
 * @brief Computes one oriented face contribution from the four limiting interiors.
 * @param state Occupied operand and side bits at an open cell.
 * @param op Requested material rule.
 * @return Positive for a back-only cell, negative for front-only and zero otherwise.
 */
[[nodiscard]] int BoundarySign(unsigned state, BoolOp op) noexcept {
    const auto a = state & 3u, b = (state >> 2) & 3u;
    const auto material = op == BoolOp::UNION ? a | b : op == BoolOp::CUT ? a & ~b : a & b;
    return int(material & 1u) - int(material >> 1);
}
}

/**
 * @brief Clears the previous support while retaining scratch capacity.
 * @param epsilon Absolute model resolution.
 */
void Overlay::Reset(double epsilon) {
    epsilon_ = epsilon;
    points_.clear();
    edges_.clear();
    spans_.clear();
    forward_.clear();
    reverse_.clear();
}

/**
 * @brief Canonicalizes endpoints from independent face traversals.
 * @param p Position in the local orthonormal frame.
 * @return Stable local index through the next reset.
 */
unsigned Overlay::Node(Point p) {
    for (unsigned i = 0; i < points_.size(); ++i) {
        const auto d = Position(i) - p;
        if (glm::dot(d, d) <= epsilon_ * epsilon_) {
            return i;
        }
    }
    points_.emplace_back(p, 0.);
    return unsigned(points_.size() - 1);
}

/**
 * @brief Records the owning limiting regions on a directed interval.
 * @param a First node.
 * @param b Second node.
 * @param mask Side bits with material to the left.
 */
void Overlay::Add(unsigned a, unsigned b, unsigned mask) {
    edges_.emplace_back(a, b, mask);
}

/**
 * @brief Intersects proper crossings, then includes endpoints on overlapping segments.
 * @return True for a bounded subdivision with distinct consecutive vertices.
 */
bool Overlay::Intersect() {
    if (edges_.size() > kSpanLimit || points_.size() > kMaxNodes) {
        return false;
    }

    /*
     * Endpoint contacts and collinear overlaps already have their nodes.
     * A proper crossing contributes exactly one additional common node.
     */
    for (std::size_t i = 0; i < edges_.size(); ++i) {
        const auto edge = edges_[i];
        const auto a = Position(edge.x), b = Position(edge.y);
        if (edge.x == edge.y) {
            return false;
        }
        const auto low = glm::min(a, b), high = glm::max(a, b);
        for (std::size_t j = 0; j < i; ++j) {
            const auto other = edges_[j];
            if (edge.x == other.x || edge.x == other.y || edge.y == other.x || edge.y == other.y) {
                continue;
            }
            const auto c = Position(other.x), d = Position(other.y);
            if (glm::any(glm::lessThan(glm::max(c, d), low)) ||
                glm::any(glm::greaterThan(glm::min(c, d), high))) {
                continue;
            }
            const double u = Orientation(a, b, c), v = Orientation(a, b, d);
            if (u == 0. || v == 0. || (u < 0.) == (v < 0.)) {
                continue;
            }
            const double x = Orientation(c, d, a), y = Orientation(c, d, b);
            if (x == 0. || y == 0. || (x < 0.) == (y < 0.)) {
                continue;
            }

            /*
             * Exact predicate signs can come from expansion arithmetic. Use
             * fresh determinants for interpolation, independent of those signs.
             */
            const auto r = b - a, s = d - c, q = c - a;
            const auto denom = std::fma(r.x, s.y, -r.y * s.x);
            if (denom == 0.) {
                return false;
            }
            const auto t = std::fma(q.x, s.y, -q.y * s.x) / denom;

            /*
             * Preserve constant coordinates from either parent exactly.
             * A one-ulp height drift on a meridian creates a spurious taper.
             */
            auto hit = a + t * r;
            for (int axis = 0; axis < 2; ++axis) {
                if (s[axis] == 0.) {
                    hit[axis] = c[axis];
                }
            }
            if (!(t >= 0. && t <= 1.) || Node(hit) >= kMaxNodes) {
                return false;
            }
        }
    }

    /*
     * Project every incident vertex onto its parent segment. Shared indices
     * make coincident intervals identical even with different subdivisions.
     */
    for (const auto edge : edges_) {
        const auto   a = Position(edge.x), b = Position(edge.y), d = b - a;
        const double length  = glm::length(d);
        const auto   tangent = d / length;
        order_.clear();
        order_.emplace_back(0., edge.x);
        order_.emplace_back(length, edge.y);
        for (unsigned v = 0; v < points_.size(); ++v) {
            if (v == edge.x || v == edge.y) {
                continue;
            }
            const auto offset   = Position(v) - a;
            const auto distance = glm::dot(offset, tangent);
            if (distance > 0. && distance < length &&
                std::abs(offset.x * tangent.y - offset.y * tangent.x) <= epsilon_) {
                order_.emplace_back(distance, v);
            }
        }
        if (order_.size() > 2) {
            std::sort(order_.begin(), order_.end());
        }
        for (std::size_t i = 1; i < order_.size(); ++i) {
            const auto x = order_[i - 1].second, y = order_[i].second;
            if (!(order_[i].first - order_[i - 1].first > epsilon_) ||
                spans_.size() >= kSpanLimit) {
                return false;
            }
            spans_.emplace_back(std::min(x, y), std::max(x, y), x < y ? edge.z : edge.z << 4);
        }
    }
    return true;
}

/**
 * @brief Accumulates directed masks on identical spans and checks every layer separately.
 * @return True for balanced contours without repeated same-sense boundaries.
 */
bool Overlay::Combine() {
    const auto key = [](glm::uvec3 e) { return (std::uint64_t(e.x) << 32) | e.y; };
    std::ranges::sort(spans_, {}, key);
    balance_.assign(points_.size(), glm::ivec4{});
    std::size_t count = 0;
    for (std::size_t i = 0; i < spans_.size();) {
        auto edge = spans_[i++];
        while (i < spans_.size() && key(spans_[i]) == key(edge)) {
            if (edge.z & spans_[i].z) {
                return false;
            }
            edge.z |= spans_[i++].z;
        }

        /*
         * Opposite occurrences cancel at a tangent edge or an internal seam.
         */
        const auto both = edge.z & (edge.z >> 4);
        edge.z &= ~(both | (both << 4));
        if (edge.z == 0) {
            continue;
        }
        for (int bit = 0; bit < 4; ++bit) {
            const int delta = int((edge.z >> bit) & 1u) - int((edge.z >> (bit + 4)) & 1u);
            balance_[edge.x][bit] += delta;
            balance_[edge.y][bit] -= delta;
        }
        spans_[count++] = edge;
    }
    spans_.resize(count);
    return std::ranges::all_of(balance_, [](glm::ivec4 v) { return v == glm::ivec4{}; });
}

/**
 * @brief Uses boundary direction for incident layers and a half-open ray for all others.
 * @param op Material selection rule.
 * @return True if the selected boundary has consistent face senses.
 */
bool Overlay::Select(BoolOp op) {
    for (const auto edge : spans_) {
        const auto probe = (Position(edge.x) + Position(edge.y)) * .5;
        const auto left = edge.z & 15u, right = edge.z >> 4;
        unsigned   inside = 0;
        for (const auto other : spans_) {
            const auto relevant = (other.z | (other.z >> 4)) & 15u & ~(left | right);
            if (!relevant) {
                continue;
            }
            const auto a = Position(other.x), b = Position(other.y);
            if ((a.y > probe.y) != (b.y > probe.y) &&
                (Orientation(a, b, probe) > 0.) == (b.y > a.y)) {
                inside ^= relevant;
            }
        }
        const auto a = BoundarySign(inside | left, op), b = BoundarySign(inside | right, op);
        if (a == b) {
            continue;
        }
        if (a && b) {
            return false;
        }
        auto& output = (a + b) > 0 ? forward_ : reverse_;
        output.emplace_back(a > b ? edge.x : edge.y, a > b ? edge.y : edge.x);
    }
    return true;
}

/**
 * @brief Reconstructs separate positive and negative faces on the same support.
 * @param op Boolean operation.
 * @param result Owned rings indexed into this arrangement.
 * @return False for a nonmanifold or numerically ambiguous arrangement.
 */
bool Overlay::Resolve(BoolOp op, std::vector<PlanarFace>& result) {
    if (!Intersect() || !Combine() || !Select(op)) {
        return false;
    }
    if (forward_.empty() && reverse_.empty()) {
        return true;
    }
    Contours  contours(points_);
    PlaneForm flipped;
    flipped.dv_.y = -1.;
    return (forward_.empty() || contours.Trace(forward_, {}, {}, result)) &&
           (reverse_.empty() || contours.Trace(reverse_, flipped, {}, result));
}

/**
 * @brief Keeps the exterior of the union of any number of consistently oriented regions.
 * @param result Receives one face per disjoint area with owned holes.
 * @return False on touching components, open boundaries or unresolved crossings.
 */
bool Overlay::Unite(std::vector<PlanarFace>& result) {
    if (!Intersect()) {
        return false;
    }

    /*
     * Each normalized loop keeps material on its left. Accumulate multiplicity
     * before classifying a span so duplicate profiles reinforce each other
     * and opposite shared interfaces cancel, including partial overlaps.
     */
    const auto key = [](glm::uvec3 e) { return (std::uint64_t(e.x) << 32) | e.y; };
    std::ranges::sort(spans_, {}, key);
    std::size_t size = 0;
    for (std::size_t i = 0; i < spans_.size();) {
        const auto edge = spans_[i];
        int        jump = 0;
        do {
            jump += spans_[i++].z == 1 ? 1 : -1;
        } while (i < spans_.size() && key(spans_[i]) == key(edge));
        if (jump != 0) {
            spans_[size++] = {
                jump > 0 ? edge.x : edge.y, jump > 0 ? edge.y : edge.x, unsigned(std::abs(jump))};
        }
    }
    spans_.resize(size);

    /*
     * Cast from the midpoint in the direction most transverse to the edge.
     * Omitting the edge itself gives the winding on the ray's departure
     * side. Recover the opposite limit exactly from the signed jump, without
     * displacing a probe across a nearby thin wall.
     */
    for (const auto edge : spans_) {
        const auto   a = Position(edge.x), b = Position(edge.y);
        const auto   p        = a + (b - a) * .5;
        const bool   vertical = std::abs(b.x - a.x) > std::abs(b.y - a.y);
        const auto   height   = [&](Point v) { return vertical ? -v.x : v.y; };
        const double level    = height(p);
        if (!(level > std::min(height(a), height(b)) && level < std::max(height(a), height(b)))) {
            return false;
        }
        int winding = 0;
        for (const auto other : spans_) {
            if (other == edge) {
                continue;
            }
            const auto c = Position(other.x), e = Position(other.y);
            const bool up = height(e) > level;
            if ((height(c) > level) == up) {
                continue;
            }
            const double side = Orientation(c, e, p);
            if (side == 0.) {
                return false;
            }
            if ((side > 0.) == up) {
                winding += up ? int(other.z) : -int(other.z);
            }
        }
        const int right = winding - (height(b) > level ? 0 : int(edge.z));
        if (right < 0) {
            return false;
        }
        if (right == 0) {
            forward_.emplace_back(edge.x, edge.y);
        }
    }
    return !forward_.empty() && Contours(points_).Trace(forward_, {}, {}, result);
}

/**
 * @brief Tests equality of two oriented planar materials without building a difference shell.
 * @return Whether their split boundaries coincide, or no value if splitting failed.
 */
std::optional<bool> Overlay::Equivalent() {
    if (!Intersect() || !Combine()) {
        return std::nullopt;
    }

    /*
     * The two source masks are 1 and 4. Opposite internal edges cancel
     * during combination. Every surviving interval must occur on both
     * boundaries in the same direction, independently of subdivisions.
     */
    constexpr unsigned both = 1u | 4u;
    return std::ranges::all_of(
        spans_, [](glm::uvec3 e) { return e.z == both || e.z == (both << 4); });
}

}
