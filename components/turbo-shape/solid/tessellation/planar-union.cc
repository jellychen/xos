/**
 * @file planar-union.cc
 * @brief Recovers intersecting constraints and selects the connected material cells.
 * @details Adapted from SolidCore solidcore-tess mesher/cdt.rs. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "planar-union.h"

#include "arrangement.h"
#include "solid/construct/planar-predicates.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace XOS::TS::Solid {
namespace {
using Point = glm::dvec2;
using Edge  = glm::uvec2;
using Index = std::uint32_t;
using Ring  = std::span<const Point>;
using Loops = std::vector<std::vector<Point>>;

/**
 * @brief Maximum number of input vertices and unique triangulator vertices.
 */
constexpr Index kLimit = 500000;

/**
 * @brief One original loop and its bounds for parity classification.
 */
struct Loop {
    /**
     * @brief Borrowed boundary without its closing duplicate.
     */
    Ring ring_;

    /**
     * @brief Axis-aligned extrema in the input coordinate system.
     */
    Point low_, high_;

    /**
     * @brief Tests containment in the original loop by crossing parity.
     * @param q Cell sample.
     * @return True inside.
     */
    bool Contains(Point q) const noexcept {
        if (q.x < low_.x || q.x > high_.x || q.y < low_.y || q.y > high_.y) {
            return false;
        }
        bool inside = false;
        auto a      = ring_.back();
        for (auto b : ring_) {
            if ((a.y > q.y) != (b.y > q.y) && q.x < a.x + (q.y - a.y) * (b.x - a.x) / (b.y - a.y)) {
                inside = !inside;
            }
            a = b;
        }
        return inside;
    }
};

/**
 * @brief Shared vertex handles, source indices and per-edge subdivision chains.
 */
class UnionFill {
public:

    /**
     * @brief Flattens and triangulates all closed loops.
     * @param regions Unmodified source regions.
     * @return An independent mesh or a diagnostic.
     */
    PlanarMesh Build(std::span<const Loops> regions) {
        if (regions.empty()) {
            return {};
        }
        for (const auto& group : regions) {
            if (group.empty()) {
                return {};
            }
            auto&  loops = regions_.emplace_back();
            double best  = -1.;
            for (Ring ring : group) {
                if (ring.size() > 1 && ring.front() == ring.back()) {
                    ring = ring.first(ring.size() - 1);
                }
                if (ring.size() < 3 || ring.size() > kLimit - result_.points_.size()) {
                    return {};
                }
                Loop   loop{ring, ring.front(), ring.front()};
                double area  = 0.;
                Index  first = 0, previous = 0;
                for (std::size_t i = 0; i < ring.size(); ++i) {
                    const auto p = ring[i], q = ring[(i + 1) % ring.size()];
                    if (!(std::abs(p.x) <= 0x1p201 && std::abs(p.y) <= 0x1p201)) {
                        return {};
                    }
                    loop.low_  = glm::min(loop.low_, p);
                    loop.high_ = glm::max(loop.high_, p);
                    area += p.x * q.y - q.x * p.y;
                    const auto id = Node(p, Index(result_.points_.size()));
                    result_.points_.push_back(p);
                    if (!i) {
                        first = id;
                    } else if (previous != id) {
                        edges_.emplace_back(previous, id);
                    }
                    previous = id;
                }
                if (first != previous) {
                    edges_.emplace_back(previous, first);
                }
                loops.push_back(loop);
                if (std::abs(area) >= best) {
                    best = std::abs(area);
                    std::swap(loops.front(), loops.back());
                }
            }
        }
        const auto inside = [&](Point q) {
            for (const auto& loops : regions_) {
                if (loops.front().Contains(q) &&
                    std::none_of(loops.begin() + 1, loops.end(), [&](const Loop& loop) {
                        return loop.Contains(q);
                    })) {
                    return true;
                }
            }
            return false;
        };
        if (!Split() || !Detail::FillArrangement(section_, segments_, inside)) {
            return {{}, {}, BodyStatus::TOPOLOGY};
        }
        for (auto& t : section_.fill_) {
            for (int j = 0; j < 3; ++j) {
                auto& id = source_[t[j]];
                if (id == kMissing) {
                    id = Index(result_.points_.size());
                    result_.points_.push_back(section_.points_[t[j]]);
                }
                t[j] = id;
            }
        }
        result_.triangles_ = std::move(section_.fill_);
        result_.status_    = BodyStatus::SUCCESS;
        return std::move(result_);
    }

private:

    /**
     * @brief Merges coincident vertices while retaining the first original index.
     * @param p Position in model space.
     * @param source Original index or the crossing sentinel.
     * @return Dense handle for the triangulator.
     */
    Index Node(Point p, Index source) {
        for (int j = 0; j < 2; ++j) {
            if (std::abs(p[j]) < 0x1p-142) {
                p[j] = 0.;
            }
        }
        auto [it, added] = nodes_.try_emplace({p.x, p.y}, Index(source_.size()));
        if (added) {
            section_.points_.push_back(p);
            source_.push_back(source);
        }
        return it->second;
    }

    /**
     * @brief Splits overlapping or crossing constraints at each shared vertex.
     * @param i First edge.
     * @param j Second edge.
     * @return False for an unresolved or over-budget intersection.
     */
    bool Intersect(Index i, Index j) {
        const auto first = edges_[i], second = edges_[j];
        const auto a = section_.points_[first.x], b = section_.points_[first.y],
                   c = section_.points_[second.x], d = section_.points_[second.y];
        if (std::max(a.y, b.y) < std::min(c.y, d.y) || std::max(c.y, d.y) < std::min(a.y, b.y)) {
            return true;
        }
        const auto u = Detail::Orientation(a, b, c), v = Detail::Orientation(a, b, d);
        const auto w = Detail::Orientation(c, d, a), z = Detail::Orientation(c, d, b);
        const auto split = [&](Index edge, Index vertex, Point p, Point q, Point r) {
            if (vertex != edges_[edge].x && vertex != edges_[edge].y && r.x >= std::min(p.x, q.x) &&
                r.x <= std::max(p.x, q.x) && r.y >= std::min(p.y, q.y) &&
                r.y <= std::max(p.y, q.y)) {
                cuts_[edge].push_back(vertex);
            }
        };
        if (!u || !v || !w || !z) {
            if (!u) {
                split(i, second.x, a, b, c);
            }
            if (!v) {
                split(i, second.y, a, b, d);
            }
            if (!w) {
                split(j, first.x, c, d, a);
            }
            if (!z) {
                split(j, first.y, c, d, b);
            }
        } else if ((u < 0.) != (v < 0.) && (w < 0.) != (z < 0.)) {
            const Point n{b.y - a.y, a.x - b.x}, m{d.y - c.y, c.x - d.x};
            const auto  k = glm::dot(n, a), l = glm::dot(m, c), det = n.x * m.y - m.x * n.y;
            if (!det) {
                return false;
            }
            const Point q{(m.y * k - n.y * l) / det, (n.x * l - m.x * k) / det};
            if (!(std::abs(q.x) <= 0x1p201 && std::abs(q.y) <= 0x1p201)) {
                return false;
            }
            const auto id = Node(q, kMissing);
            if (source_.size() > kLimit) {
                return false;
            }
            cuts_[i].push_back(id);
            cuts_[j].push_back(id);
        }
        return true;
    }

    /**
     * @brief Orders intersections along each source constraint before edge recovery.
     * @return False on cancellation or an exhausted arrangement budget.
     */
    bool Split() {
        const auto& p = section_.points_;
        cuts_.resize(edges_.size());
        std::vector<Index> order(edges_.size());
        std::iota(order.begin(), order.end(), 0u);
        const auto low = [&](Index i) { return std::min(p[edges_[i].x].x, p[edges_[i].y].x); };
        std::stable_sort(
            order.begin(), order.end(), [&](Index i, Index j) { return low(i) < low(j); });
        std::size_t budget = 1u << 24;
        for (auto it = order.begin(); it != order.end(); ++it) {
            if (WorkScope::Cancelled()) {
                return false;
            }
            const auto e   = edges_[*it];
            const auto end = std::max(p[e.x].x, p[e.y].x);
            for (auto next = it + 1; next != order.end() && low(*next) <= end; ++next) {
                if (!budget-- || !Intersect(*it, *next)) {
                    return false;
                }
            }
        }
        for (Index i = 0; i < edges_.size(); ++i) {
            const auto e    = edges_[i];
            auto&      cuts = cuts_[i];
            auto       last = e.x;
            const auto dir  = p[e.y] - p[e.x];
            const int  axis = std::abs(dir.x) > std::abs(dir.y) ? 0 : 1;
            std::sort(cuts.begin(), cuts.end(), [&](Index a, Index b) {
                return dir[axis] > 0. ? p[a][axis] < p[b][axis] : p[b][axis] < p[a][axis];
            });
            for (auto v : cuts) {
                if (last != v) {
                    segments_.emplace_back(last, v);
                    last = v;
                }
            }
            if (last != e.y) {
                segments_.emplace_back(last, e.y);
            }
        }
        return true;
    }

    /**
     * @brief An intersection receives an output index upon first use.
     */
    static constexpr Index kMissing = ~Index{0};
    /**
     * @brief Result built separately from the triangulation workspace.
     */
    PlanarMesh result_;
    /**
     * @brief Unique vertices and recovered triangles.
     */
    Detail::Section section_;
    /**
     * @brief Coordinate lookup with stable first occurrences.
     */
    std::map<std::pair<double, double>, Index> nodes_;
    /**
     * @brief Input index or first emitted crossing index by handle.
     */
    std::vector<Index> source_;
    /**
     * @brief Original and split directed constraints.
     */
    std::vector<Edge> edges_, segments_;
    /**
     * @brief Ordered internal vertices for each constraint.
     */
    std::vector<std::vector<Index>> cuts_;
    /**
     * @brief Original loops with each outline in the first slot.
     */
    std::vector<std::vector<Loop>> regions_;
};
}

/**
 * @brief Fills the union of regions using the largest absolute-area loop of each as its outline.
 * @param regions Groups of planar loops, with optional repeated closing points.
 * @return Counterclockwise material triangles, original vertices followed by used crossings, or an
 * empty failure. Boundary pinches are refused.
 */
PlanarMesh TriangulateUnion(std::span<const std::vector<std::vector<glm::dvec2>>> regions) {
    return UnionFill{}.Build(regions);
}
}
