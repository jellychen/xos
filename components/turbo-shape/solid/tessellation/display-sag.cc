/**
 * @file display-sag.cc
 * @brief Refines common interior sides against the chart while protecting all boundary nodes.
 * @details C++20 adaptation of SolidCore solidcore-tess and cad-mesh. See solid/NOTICE.
 */

#include "display-rules.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <unordered_map>
#include <glm/geometric.hpp>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid {

namespace Detail {
namespace {

using Id                 = std::uint32_t;
using Key                = std::uint64_t;
using Triangle           = glm::uvec3;
using UV                 = glm::dvec2;
using Point              = glm::dvec3;
constexpr Id     kAbsent = UINT32_MAX;
constexpr double kDegree = std::numbers::pi / 180.;

/**
 * @brief Packs two unordered face-local node indices.
 * @param a Edge endpoint.
 * @param b Other endpoint.
 * @return Key ordered by lower then upper index.
 */
Key Edge(Id a, Id b) noexcept {
    return (Key(std::min(a, b)) << 32) | Key(std::max(a, b));
}

/**
 * @brief Rotates a triangle to put a given side first.
 * @param t Input triangle.
 * @param key Undirected side.
 * @return Cyclically reordered corners.
 */
Triangle Along(Triangle t, Key key) noexcept {
    if (Edge(t.x, t.y) == key) {
        return t;
    }
    return Edge(t.y, t.z) == key ? Triangle(t.y, t.z, t.x) : Triangle(t.z, t.x, t.y);
}

/**
 * @brief Up to two adjacent triangles, with a cached normal sag at the edge midpoint.
 */
struct Side {
    /**
     * @brief Indices in the current triangle table and an optional cached midpoint measurement.
     */
    Id     first_ = kAbsent, second_ = kAbsent;
    double sag_ = -1.;

    /**
     * @brief Retags a neighbour without changing the shared geometry.
     * @param from Previous incident triangle.
     * @param to Replacing triangle.
     */
    void Replace(Id from, Id to) noexcept {
        (first_ == from ? first_ : second_) = to;
    }
};

/**
 * @brief Maintains a conforming triangulation while evaluating the curvature of a native support.
 */
class Refinement {
public:

    /**
     * @brief Uses the face boundary as an immutable prefix for every operation.
     * @param support Surface to evaluate.
     * @param chord Chord error budget.
     * @param poles Two-pole spherical chart.
     * @param face Mutable display candidate.
     */
    Refinement(const Surface& support, double chord, bool poles, FacePlan& face)
        : s_(support), tol_(chord), poles_(poles), f_(face) {
    }

    /**
     * @brief Refines interior edges with the largest normal departures first.
     * @return True when no unresolved sides or budget failures remain.
     */
    bool Run() {
        const auto limit = f_.uv_.size() + 20000;
        positions_.reserve(f_.uv_.size());
        for (auto uv : f_.uv_) {
            const auto p = s_.Point(uv.x, uv.y);
            if (!p) {
                return false;
            }
            positions_.push_back(*p);
        }
        sides_.reserve(2 * f_.triangles_.size());
        std::vector<Id> todo(f_.triangles_.size());
        for (Id i = 0; i < f_.triangles_.size(); ++i) {
            const auto t              = f_.triangles_[i];
            todo[todo.size() - 1 - i] = i;
            for (int j = 0; j < 3; ++j) {
                auto& side = sides_[Edge(t[j], t[(j + 1) % 3])];
                if (side.second_ != kAbsent) {
                    return false;
                }
                (side.first_ == kAbsent ? side.first_ : side.second_) = i;
            }
        }
        while (!todo.empty()) {
            const auto i = todo.back();
            todo.pop_back();
            const auto t     = f_.triangles_[i];
            double     worst = 0.;
            Key        edge  = 0;
            for (int j = 0; j < 3; ++j) {
                const auto a = t[j], b = t[(j + 1) % 3];
                const auto key = Edge(a, b);
                auto&      e   = sides_.at(key);
                if (e.second_ == kAbsent || glm::distance(Pos(a), Pos(b)) <= tol_ * 1.e-3) {
                    continue;
                }
                if (e.sag_ < 0.) {
                    e.sag_ = Off(Mean({a, b}), .5 * (positions_[a] + positions_[b]));
                }
                if (e.sag_ >= worst) {
                    worst = e.sag_;
                    edge  = key;
                }
            }
            if (worst <= .25 * tol_ ||
                (worst <= tol_ &&
                 Off(Mean({t.x, t.y, t.z}),
                     (positions_[t.x] + positions_[t.y] + positions_[t.z]) * (1. / 3.)) <= tol_)) {
                continue;
            }
            if (f_.uv_.size() >= limit) {
                return false;
            }
            edge      = LongSide(t, 150.).value_or(edge);
            auto from = i;
            for (;;) {
                const auto& pair  = sides_.at(edge);
                const auto  other = pair.first_ == from ? pair.second_ : pair.first_;
                const auto  next  = LongSide(f_.triangles_[other], 90.);
                if (!next || *next == edge) {
                    break;
                }
                from = other;
                edge = *next;
            }
            if (from != i) {
                todo.push_back(i);
            }
            if (!Split(edge, todo)) {
                return false;
            }
        }
        Improve();
        return true;
    }

private:

    /**
     * @brief Returns the point held in the display mesh.
     * @param i Node index.
     * @return Boundary position or exact interior sample.
     */
    Point Pos(Id i) const noexcept {
        return i < f_.fixed_.size() ? f_.fixed_[i] : positions_[i];
    }

    /**
     * @brief Averages the free parameter directions only at a collapsed pole.
     * @param ids Two or three nodes.
     * @return Parameter mean at which sag is tested.
     */
    UV Mean(std::initializer_list<Id> ids) const noexcept {
        UV       sum{};
        double   u     = 0.;
        unsigned count = 0;
        for (auto i : ids) {
            const auto uv = f_.uv_[i];
            sum += uv;
            if (!poles_ || (uv.y != 0. && uv.y != 1.)) {
                u += uv.x;
                ++count;
            }
        }
        return {count ? u / count : sum.x / ids.size(), sum.y / ids.size()};
    }

    /**
     * @brief Measures departure along the surface normal.
     * @param uv Position in parameter space.
     * @param flat Point on the display facet.
     * @return Normal sag or full displacement at a pole.
     */
    double Off(UV uv, Point flat) const noexcept {
        const auto jet = s_.Jet(uv.x, uv.y, 1);
        if (!jet) {
            return std::numeric_limits<double>::infinity();
        }
        const auto n = jet->Normal();
        return n ? std::abs(glm::dot(jet->point_ - flat, *n)) : glm::distance(jet->point_, flat);
    }

    /**
     * @brief Chooses the longest internal side opposite an overly wide angle.
     * @param t Incident triangle.
     * @param degrees Maximum angle.
     * @return Internal side to split first, if any.
     */
    std::optional<Key> LongSide(Triangle t, double degrees) const noexcept {
        double length[3];
        int    k = 0;
        for (int j = 0; j < 3; ++j) {
            length[j] = glm::distance(Pos(t[j]), Pos(t[(j + 1) % 3]));
            if (length[j] >= length[k]) {
                k = j;
            }
        }
        const auto l = length[k], a = length[(k + 1) % 3], b = length[(k + 2) % 3];
        const Key  edge = Edge(t[k], t[(k + 1) % 3]);
        if (a > 0. && b > 0. && l > tol_ * 1.e-3 &&
            (a * a + b * b - l * l) / (2. * a * b) < std::cos(degrees * kDegree) &&
            sides_.at(edge).second_ != kAbsent) {
            return edge;
        }
        return {};
    }

    /**
     * @brief Bisects a common side, reattaching the two affected triangles in their own winding.
     * @param edge Interior side.
     * @param todo Stack to revisit both children of both parents.
     * @return True once the new point and all four children have been inserted.
     */
    bool Split(Key edge, std::vector<Id>& todo) {
        const auto uv = Mean({Id(edge >> 32), Id(edge)});
        const auto p  = s_.Point(uv.x, uv.y);
        if (!p) {
            return false;
        }
        const auto m = Id(f_.uv_.size());
        f_.uv_.push_back(uv);
        positions_.push_back(*p);
        const auto pair = sides_.at(edge);
        sides_.erase(edge);
        for (const auto i : {pair.first_, pair.second_}) {
            const auto t = Along(f_.triangles_[i], edge);
            const Id   a = t.x, b = t.y, c = t.z;
            const Id   j     = Id(f_.triangles_.size());
            f_.triangles_[i] = {a, m, c};
            f_.triangles_.emplace_back(m, b, c);
            sides_.at(Edge(b, c)).Replace(i, j);
            sides_[Edge(m, c)] = {i, j};
            for (auto [key, id] : {
                     std::pair{Edge(a, m), i},
                     std::pair{Edge(m, b), j}
            }) {
                auto& side                                            = sides_[key];
                (side.first_ == kAbsent ? side.first_ : side.second_) = id;
            }
            todo.push_back(i);
            todo.push_back(j);
        }
        return true;
    }

    /**
     * @brief Computes signed double area in native parameters.
     * @param t Local facet.
     * @return Signed parameter area.
     */
    double Area(Triangle t) const noexcept {
        const auto a = f_.uv_[t.y] - f_.uv_[t.x], b = f_.uv_[t.z] - f_.uv_[t.x];
        return a.x * b.y - b.x * a.y;
    }

    /**
     * @brief Compares a facet normal and centroid to the native surface.
     * @param t Local facet.
     * @return Normal deviation, oriented area projection and centroid departure.
     */
    Point Metrics(Triangle t) const noexcept {
        const auto a = Pos(t.x), b = Pos(t.y), c = Pos(t.z);
        const auto uv  = Mean({t.x, t.y, t.z});
        const auto jet = s_.Jet(uv.x, uv.y, 1);
        if (!jet || !jet->Normal()) {
            return {};
        }
        const auto   area = glm::cross(b - a, c - a), n = *jet->Normal();
        const double alignment = glm::dot(area, n);
        const double angle = std::acos(std::clamp(std::abs(alignment) / glm::length(area), 0., 1.));
        return {angle, alignment, std::abs(glm::dot(jet->point_ - (a + b + c) * (1. / 3.), n))};
    }

    /**
     * @brief Tests the minimum angle of a proposed facet.
     * @param t Local triangle.
     * @return True if no corner is smaller than the flip limit.
     */
    bool Regular(Triangle t) const noexcept {
        for (int j = 0; j < 3; ++j) {
            const auto   p = Pos(t[j]);
            const auto   a = Pos(t[(j + 1) % 3]) - p, b = Pos(t[(j + 2) % 3]) - p;
            const double scale = glm::length(a) * glm::length(b);
            if (!(scale > 0.) || glm::dot(a, b) > std::cos(1.e-3) * scale) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Flips only when both new facets improve shading without increasing tolerated sag.
     */
    void Improve() {
        std::vector<Key> queue;
        queue.reserve(sides_.size());
        for (const auto& [key, side] : sides_) {
            if (side.second_ != kAbsent) {
                queue.push_back(key);
            }
        }
        std::sort(queue.begin(), queue.end());
        std::vector<Point> metrics;
        metrics.reserve(f_.triangles_.size());
        for (auto t : f_.triangles_) {
            metrics.push_back(Metrics(t));
        }
        auto budget = 8 * f_.triangles_.size();
        while (!queue.empty() && budget) {
            const auto e = queue.back();
            queue.pop_back();
            const auto it = sides_.find(e);
            if (it == sides_.end() || it->second.second_ == kAbsent) {
                continue;
            }
            const Id     i = it->second.first_, j = it->second.second_;
            const auto   ma = metrics[i], mb = metrics[j];
            const double limit = std::max(ma.x, mb.x) - kDegree;
            if (!(limit > 0.)) {
                continue;
            }
            const auto     left = Along(f_.triangles_[i], e), right = Along(f_.triangles_[j], e);
            const Id       a = left.x, b = left.y, c = left.z, d = right.z;
            const Triangle x{a, d, c}, y{d, b, c};
            const double   sign = std::copysign(1., Area(left));
            if (c == d || sides_.contains(Edge(c, d)) || Area(left) == 0. ||
                Area(right) * sign <= 0. || Area(x) * sign <= 0. || Area(y) * sign <= 0.) {
                continue;
            }
            const auto mx = Metrics(x);
            if (!(mx.x < limit && mx.y * sign > 0.)) {
                continue;
            }
            const auto my = Metrics(y);
            if (!(my.x < limit && my.y * sign > 0.) || !Regular(x) || !Regular(y)) {
                continue;
            }
            const double allowed =
                std::max({tol_, Off(Mean({a, b}), .5 * (Pos(a) + Pos(b))), ma.z, mb.z});
            if (Off(Mean({c, d}), .5 * (Pos(c) + Pos(d))) > allowed || mx.z > allowed ||
                my.z > allowed) {
                continue;
            }
            --budget;
            metrics[i]       = mx;
            metrics[j]       = my;
            f_.triangles_[i] = x;
            f_.triangles_[j] = y;
            sides_.erase(e);
            sides_[Edge(c, d)] = {i, j};
            sides_.at(Edge(a, d)).Replace(j, i);
            sides_.at(Edge(b, c)).Replace(i, j);
            for (const auto key : {Edge(a, d), Edge(d, b), Edge(b, c), Edge(c, a)}) {
                if (sides_.at(key).second_ != kAbsent) {
                    queue.push_back(key);
                }
            }
        }
    }

    /**
     * @brief Surface reference, tolerances and borrowed output.
     */
    const Surface& s_;
    double         tol_;
    bool           poles_;
    FacePlan&      f_;

    /**
     * @brief Lifted chart coordinates and current triangle neighbours.
     */
    std::vector<Point>            positions_;
    std::unordered_map<Key, Side> sides_;
};
}

/**
 * @brief Applies the native normal-departure and diagonal improvement passes.
 * @param support Original display surface.
 * @param chord Requested chord tolerance.
 * @param poles Whether the U direction collapses at either end of V.
 * @param face Mutable plan candidate.
 * @return True if all refinement finished within the face budget.
 */
bool RefineDisplay(const Surface& support, double chord, bool poles, FacePlan& face) {
    return Refinement(support, chord, poles, face).Run();
}
}

}
