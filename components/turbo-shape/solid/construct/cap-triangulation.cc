/**
 * @file cap-triangulation.cc
 * @brief Triangulates planar caps without inserting permanent edges into their boundary loops.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "planar-predicates.h"
#include "section.h"
#include "solid/tessellation/arrangement.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Point           = glm::dvec2;
using Index           = std::uint32_t;
constexpr Index kNone = std::numeric_limits<Index>::max();

/**
 * @brief One directed arc. Its mate is the next or previous slot of the same pair.
 */
struct Arc {
    /**
     * @brief Start vertex, next arc in the left triangle, and classification flags.
     */
    Index start_, next_ = kNone;
    bool  fixed_ = false, active_ = false, seen_ = false;
};

/**
 * @brief Incremental constrained Delaunay fill for simple planar loops with disjoint holes.
 * @details Boundary insertion, constraint recovery and component classification follow
 * solidcore-tess. No surface refinement is requested for this planar path.
 */
class PlanarFill {
public:

    /**
     * @brief Attaches to a validated boundary for one triangulation.
     * @param section Normalized simple profiles.
     */
    explicit PlanarFill(const Section& section)
        : s_(section), p_(section.points_), spoke_(p_.size(), kNone), outgoing_(p_.size(), kNone) {
        arcs_.reserve(6 * p_.size());
        pending_.reserve(32);
        strip_.reserve(16);
    }

    /**
     * @brief Inserts the points and recovers each boundary segment in input order.
     * @param triangles Interior counterclockwise triangles.
     * @return False if constraints could not be recovered within the work limit.
     */
    bool Run(std::vector<glm::uvec3>& triangles) {
        if (!InsertAll()) {
            return false;
        }
        for (Index ring = 0; ring + 1 < s_.offsets_.size(); ++ring) {
            const auto first = s_.offsets_[ring], end = s_.offsets_[ring + 1];
            for (Index i = first; i < end; ++i) {
                if (!Constrain(i, i + 1 == end ? first : i + 1)) {
                    return false;
                }
            }
        }
        return Collect(triangles, [&](Point p) { return Inside(p); });
    }

    /**
     * @brief Recovers pre-split constraint chains before the union flood.
     * @param segments Directed constraint pairs.
     * @param inside Cell classification in the original regions.
     * @param triangles Output material triangles.
     * @return True on successful recovery.
     */
    bool RunArrangement(
        std::span<const glm::uvec2>       segments,
        const std::function<bool(Point)>& inside,
        std::vector<glm::uvec3>&          triangles) {
        if (!InsertAll()) {
            return false;
        }
        for (auto edge : segments) {
            if (!Constrain(edge.x, edge.y)) {
                return false;
            }
        }
        if (!Collect<true>(triangles, inside)) {
            return false;
        }
        // A second outgoing boundary at the same vertex would pinch two material fans.
        std::fill(outgoing_.begin(), outgoing_.end(), kNone);
        for (Index h = 0; h < arcs_.size(); ++h) {
            if (arcs_[h].active_ && !arcs_[h ^ 1].active_) {
                auto& arc = outgoing_[Start(h)];
                if (arc != kNone) {
                    return false;
                }
                arc = h;
            }
        }
        return true;
    }

private:

    /**
     * @brief Inserts the unique input vertices in order.
     * @return True for a noncollinear Delaunay triangulation.
     */
    bool InsertAll() {
        Index apex = 2;
        while (apex < p_.size() && Side(0, 1, apex) == 0.) {
            ++apex;
        }
        if (apex == p_.size()) {
            return false;
        }
        if (apex == 2) {
            const auto h = Side(0, 1, 2) > 0. ? Pair(0, 1) : Pair(1, 0);
            Extend(h, 2);
        } else {
            std::vector<Index> line(apex);
            std::iota(line.begin(), line.end(), 0u);
            std::sort(line.begin(), line.end(), [&](Index a, Index b) {
                return p_[a].x == p_[b].x ? p_[a].y < p_[b].y : p_[a].x < p_[b].x;
            });
            if (Side(line.front(), line.back(), apex) < 0.) {
                std::reverse(line.begin(), line.end());
            }
            for (Index i = 1; i < apex; ++i) {
                Extend(Pair(line[i - 1], line[i]), apex);
            }
        }
        pending_.clear();
        for (auto i = apex + 1; i < p_.size(); ++i) {
            if (!Insert(i) || !Legalize(false)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Tests the side of a directed line using filtered orientation.
     * @param a Start.
     * @param b End.
     * @param v Query vertex.
     * @return Signed orientation.
     */
    double Side(Index a, Index b, Index v) const noexcept {
        return Orientation(p_[a], p_[b], p_[v]);
    }

    /**
     * @brief Reads a triangle successor.
     * @param h Arc with an incident triangle.
     * @return Next counterclockwise arc.
     */
    Index Next(Index h) const noexcept {
        return arcs_[h].next_;
    }

    /**
     * @brief Reads the initial vertex.
     * @param h Directed arc.
     * @return Dense vertex index.
     */
    Index Start(Index h) const noexcept {
        return arcs_[h].start_;
    }

    /**
     * @brief Creates a reciprocal pair without assigning faces.
     * @param a First endpoint.
     * @param b Second endpoint.
     * @return Arc from a to b.
     */
    Index Pair(Index a, Index b) {
        const auto h = Index(arcs_.size());
        arcs_.push_back({a});
        arcs_.push_back({b});
        return h;
    }

    /**
     * @brief Connects three directed arcs in counterclockwise order.
     * @param a First arc.
     * @param b Second arc.
     * @param c Closing arc.
     */
    void Link(Index a, Index b, Index c) noexcept {
        arcs_[a].next_      = b;
        arcs_[b].next_      = c;
        arcs_[c].next_      = a;
        outgoing_[Start(a)] = a;
        outgoing_[Start(b)] = b;
        outgoing_[Start(c)] = c;
        hint_               = a;
    }

    /**
     * @brief Shares a radial edge between two triangles of the current insertion.
     * @param v Existing vertex.
     * @param point New vertex.
     * @return Arc from the existing vertex towards the new one.
     */
    Index Spoke(Index v, Index point) {
        auto& h = spoke_[v];
        if (h == kNone || Start(h ^ 1) != point) {
            h = Pair(v, point);
        }
        return h;
    }

    /**
     * @brief Constructs a triangle on a cavity rim and schedules the rim edge for testing.
     * @param h Rim arc.
     * @param point Inserted point on its left.
     */
    void Extend(Index h, Index point) {
        const auto a = Start(h), b = Start(h ^ 1);
        const auto x = Spoke(b, point), y = Spoke(a, point);
        Link(h, x, y ^ 1);
        if (Next(h ^ 1) != kNone) {
            pending_.push_back(h);
        }
    }

    /**
     * @brief Locates the new vertex by walking from the previous insertion.
     * @param point New vertex.
     * @return True for a complete interior split or visible hull extension.
     */
    bool Insert(Index point) {
        auto h = hint_;
        for (std::size_t walk = 0; walk < arcs_.size(); ++walk) {
            const auto a = Next(h), b = Next(a);
            Index      split = kNone, cross = kNone;
            for (const auto e : {h, a, b}) {
                const auto turn = Side(Start(e), Start(e ^ 1), point);
                if (turn < 0.) {
                    cross = e;
                    break;
                }
                if (turn == 0.) {
                    split = e;
                }
            }
            if (cross != kNone) {
                h = cross ^ 1;
                if (Next(h) != kNone) {
                    continue;
                }
                /*
                 * Collect visible hull arcs before altering any incident triangles.
                 */
                strip_.clear();
                strip_.push_back(h);
                for (bool forward : {true, false}) {
                    auto edge = h;
                    while (true) {
                        edge ^= 1;
                        do {
                            if (!budget_-- || Next(edge) == kNone) {
                                return false;
                            }
                            edge = Next(edge);
                            if (forward) {
                                edge = Next(edge);
                            }
                            edge ^= 1;
                        } while (Next(edge) != kNone);
                        if (Side(Start(edge), Start(edge ^ 1), point) <= 0.) {
                            break;
                        }
                        strip_.push_back(edge);
                    }
                }
                for (const auto e : strip_) {
                    Extend(e, point);
                }
                return !strip_.empty();
            }
            if (split == kNone) {
                Extend(h, point);
                Extend(a, point);
                Extend(b, point);
            } else {
                for (const auto e : {split, split ^ 1}) {
                    if (Next(e) != kNone) {
                        const auto first = Next(e), second = Next(first);
                        arcs_[e].next_ = kNone;
                        Extend(first, point);
                        Extend(second, point);
                    }
                }
            }
            return true;
        }
        return false;
    }

    /**
     * @brief Exchanges a diagonal while keeping the four rim handles stable.
     * @param h Interior diagonal handle.
     */
    void Flip(Index h) noexcept {
        const auto a = Next(h), b = Next(a), c = Next(h ^ 1), d = Next(c);
        arcs_[h].start_     = Start(b);
        arcs_[h ^ 1].start_ = Start(d);
        Link(h, d, a);
        Link(h ^ 1, b, c);
    }

    /**
     * @brief Restores the empty circumcircle condition without flipping fixed segments.
     * @param local Restrict repairs to the strip crossed by a new constraint.
     * @return True if all eligible edges settle within the work budget.
     */
    bool Legalize(bool local) {
        while (!pending_.empty()) {
            if (!budget_--) {
                return false;
            }
            const auto h = pending_.back();
            pending_.pop_back();
            if (arcs_[h].fixed_ || (local && !arcs_[h].active_) || Next(h) == kNone ||
                Next(h ^ 1) == kNone) {
                continue;
            }
            const auto a = Next(h), b = Next(a), c = Next(h ^ 1), d = Next(c);
            if (InCircle(p_[Start(h)], p_[Start(h ^ 1)], p_[Start(b)], p_[Start(d)])) {
                /*
                 * At insertion the new point is on the left. Only the two edges of the
                 * opposite triangle can need another flip. A recovered strip has no apex.
                 */
                if (local) {
                    pending_.insert(pending_.end(), {a, b, c, d});
                } else {
                    pending_.push_back(c);
                    pending_.push_back(d);
                }
                Flip(h);
            }
        }
        return true;
    }

    /**
     * @brief Follows a segment through the incident triangles, then rotates its crossed
     * diagonals in traversal order. The last diagonal is the requested constraint.
     * @param a Start of the required edge.
     * @param b End of the required edge.
     * @return True if the edge is present and the local Delaunay condition holds.
     */
    bool Constrain(Index a, Index b) {
        Index      h       = kNone;
        const auto first   = outgoing_[a];
        auto       e       = first;
        bool       reverse = false;
        while (e != kNone) {
            if (!budget_--) {
                return false;
            }
            if (Start(e ^ 1) == b) {
                arcs_[e].fixed_ = arcs_[e ^ 1].fixed_ = true;
                return true;
            }
            if (Next(e) != kNone && Side(a, b, Start(e ^ 1)) < 0. &&
                Side(a, b, Start(Next(Next(e)))) > 0.) {
                h = Next(e);
                break;
            }
            if (!reverse && Next(e) != kNone) {
                e = Next(Next(e)) ^ 1;
                if (e == first) {
                    break;
                }
            } else {
                if (!reverse) {
                    e       = first;
                    reverse = true;
                }
                e = Next(e ^ 1);
            }
        }
        strip_.clear();
        while (h != kNone) {
            if (strip_.size() >= arcs_.size() || !budget_-- || arcs_[h].fixed_ ||
                Next(h ^ 1) == kNone) {
                return false;
            }
            strip_.push_back(h);
            const auto x = Next(h ^ 1), y = Next(x), v = Start(y);
            if (v == b) {
                break;
            }
            const auto side = Side(a, b, v);
            if (side == 0.) {
                return false;
            }
            h = side > 0. ? x : y;
        }
        if (strip_.empty()) {
            return false;
        }
        for (const auto e : strip_) {
            Flip(e);
            arcs_[e].active_ = arcs_[e ^ 1].active_ = true;
        }
        const auto last = strip_.back();
        if (Start(last) != a || Start(last ^ 1) != b) {
            return false;
        }
        arcs_[last].fixed_ = arcs_[last ^ 1].fixed_ = true;
        pending_                                    = strip_;
        if (!Legalize(true)) {
            return false;
        }
        for (const auto e : strip_) {
            arcs_[e].active_ = arcs_[e ^ 1].active_ = false;
        }
        return true;
    }

    /**
     * @brief Classifies a component by the centroid of one triangle.
     * @param q Probe in the interior of a triangle.
     * @return True inside the exterior and outside every hole.
     */
    bool Inside(Point q) const noexcept {
        for (Index i = 0; i + 1 < s_.offsets_.size(); ++i) {
            bool in = false;
            for (auto j = s_.offsets_[i]; j < s_.offsets_[i + 1]; ++j) {
                const auto a = p_[j], b = p_[s_.next_[j]];
                if ((a.y > q.y) != (b.y > q.y) &&
                    q.x < a.x + (q.y - a.y) * (b.x - a.x) / (b.y - a.y)) {
                    in = !in;
                }
            }
            if (in != (i == 0)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Floods each unconstrained triangle component without crossing trim edges.
     * @param triangles Material triangles in the source vertex indices.
     * @tparam MarkMaterial Whether to retain directed interior flags for a boundary fan check.
     * @param contains Test for a point within the component.
     * @return True when all retained faces are positively oriented.
     */
    template <bool MarkMaterial = false>
    bool Collect(std::vector<glm::uvec3>& triangles, const auto& contains) {
        for (Index h = 0; h < arcs_.size(); ++h) {
            if (Next(h) == kNone || arcs_[h].seen_) {
                continue;
            }
            const auto center = (p_[Start(h)] + p_[Start(Next(h))] + p_[Start(Next(Next(h)))]) / 3.;
            const bool inside = contains(center);
            pending_.push_back(h);
            while (!pending_.empty()) {
                const auto a = pending_.back();
                pending_.pop_back();
                if (arcs_[a].seen_) {
                    continue;
                }
                const auto b = Next(a), c = Next(b);
                if (Side(Start(a), Start(b), Start(c)) <= 0.) {
                    return false;
                }
                if (inside) {
                    triangles.emplace_back(Start(a), Start(b), Start(c));
                }
                for (const auto e : {a, b, c}) {
                    arcs_[e].seen_ = true;
                    if constexpr (MarkMaterial) {
                        arcs_[e].active_ = inside;
                    }
                    if (!arcs_[e].fixed_ && Next(e ^ 1) != kNone && !arcs_[e ^ 1].seen_) {
                        pending_.push_back(e ^ 1);
                    }
                }
            }
        }
        return true;
    }

    /**
     * @brief Input boundary, stable half-edge pairs and scratch shared across insertions.
     */
    const Section&            s_;
    const std::vector<Point>& p_;
    std::vector<Arc>          arcs_;
    std::vector<Index>        spoke_, outgoing_, pending_, strip_;
    Index                     hint_   = 0;
    std::size_t               budget_ = 128u << 20;
};

/**
 * @brief Evaluates an oriented area in local coordinates.
 * @param a First point.
 * @param b Second point.
 * @param c Third point.
 * @return Signed double area.
 */
double Turn(Point a, Point b, Point c) noexcept {
    const auto x = b - a, y = c - a;
    return x.x * y.y - x.y * y.x;
}

/**
 * @brief Requires a positive triangulation covering the signed area and every boundary edge.
 * @param s Completed profile and triangles.
 * @return True for paired diagonals and one use per oriented boundary segment.
 */
bool Verify(Section& s) {
    const auto key = [](Index a, Index b) {
        return (std::uint64_t(std::min(a, b)) << 32) | (std::uint64_t(std::max(a, b)) << 1) |
               (a < b);
    };
    std::vector<std::uint64_t> edges;
    edges.reserve(s.points_.size() + 3 * s.fill_.size());
    for (Index i = 0; i < s.points_.size(); ++i) {
        edges.push_back(key(s.next_[i], i));
    }
    double area = 0.;
    for (const auto t : s.fill_) {
        const auto   a = s.points_[t.x], b = s.points_[t.y], c = s.points_[t.z];
        const auto   twice = Turn(a, b, c);
        const double altitude =
            twice / std::max({glm::length(b - a), glm::length(c - a), glm::length(c - b)});
        if (!(altitude > s.epsilon_)) {
            return false;
        }
        s.clearance_ = std::min(s.clearance_, altitude);
        area += twice;
        edges.push_back(key(t.x, t.y));
        edges.push_back(key(t.y, t.z));
        edges.push_back(key(t.z, t.x));
    }
    if (edges.size() % 2 ||
        std::abs(.5 * area - s.area_) > s.epsilon_ * s.perimeter_ * s.points_.size()) {
        return false;
    }
    std::sort(edges.begin(), edges.end());
    for (std::size_t i = 0; i < edges.size(); i += 2) {
        if ((edges[i] & 1) || edges[i + 1] != edges[i] + 1) {
            return false;
        }
    }
    return true;
}
}

/**
 * @brief Builds one constrained triangulation and classifies each connected cell once.
 * @param section Unique arrangement points and output triangles.
 * @param segments Constraints split at crossings and at existing vertices.
 * @param inside Synchronous predicate for a sample in a connected cell.
 * @return True on successful recovery of the constraints and a consistently oriented fill.
 */
bool FillArrangement(
    Section&                               section,
    std::span<const glm::uvec2>            segments,
    const std::function<bool(glm::dvec2)>& inside) {
    return section.points_.size() >= 3 && inside &&
           PlanarFill(section).RunArrangement(segments, inside, section.fill_);
}

/**
 * @brief Fills a planar profile using the constrained Delaunay planar path of SolidCore.
 * @param section Normalized region with no overlapping or touching trims.
 * @return True for complete directed coverage and strictly positive material triangles.
 */
bool FillSection(Section& section) {
    const auto& p     = section.points_;
    const auto  count = p.size() + 2 * (section.offsets_.size() - 2) - 2;
    section.fill_.reserve(count);
    if (p.size() == 3) {
        section.fill_.emplace_back(0, section.next_[0], section.next_[section.next_[0]]);
    } else if (
        p.size() == 4 && Orientation(p[0], p[1], p[2]) > 0. && Orientation(p[1], p[2], p[3]) > 0. &&
        Orientation(p[2], p[3], p[0]) > 0. && Orientation(p[3], p[0], p[1]) > 0.) {
        if (InCircle(p[0], p[1], p[2], p[3])) {
            section.fill_.emplace_back(0, 1, 3);
            section.fill_.emplace_back(1, 2, 3);
        } else {
            section.fill_.emplace_back(0, 1, 2);
            section.fill_.emplace_back(0, 2, 3);
        }
    } else if (!PlanarFill(section).Run(section.fill_)) {
        return false;
    }
    return section.fill_.size() == count && Verify(section);
}
}

}
