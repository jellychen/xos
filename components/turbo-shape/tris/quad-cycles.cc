/**
 * @file quad-cycles.cc
 * @brief Contracts contour samples and assembles oriented cells from the remaining junctions.
 */

#include "quad-lines.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {
using Triple = std::array<Index, 3>;

/**
 * @brief Bypasses independent degree-two vertices until all chains have been contracted.
 * @param links Symmetric adjacency of the contour graph.
 */
void Splice(GridLines::Links& links) {
    for (;;) {
        std::unordered_map<Index, std::array<Index, 2>> batch;
        for (auto it = links.begin(); it != links.end();) {
            const auto& ring = it->second;
            if (ring.size() == 2) {
                const auto a = *ring.begin(), b = *std::next(ring.begin());
                if (!batch.contains(a) && !batch.contains(b)) {
                    batch[it->first] = {a, b};
                    it               = links.erase(it);
                    continue;
                }
            }
            ++it;
        }
        if (batch.empty()) {
            return;
        }
        for (const auto& [v, pair] : batch) {
            for (auto u : pair) {
                auto& row = links.at(u);
                row.erase(v);
                row.insert(u == pair.front() ? pair.back() : pair.front());
            }
        }
    }
}

/**
 * @brief Encodes one ordered arc without merging the opposite direction.
 * @param a Tail.
 * @param b Head.
 * @return Packed halfedge.
 */
uint64_t Arc(Index a, Index b) {
    return (uint64_t(a) << 32) | b;
}
}

/**
 * @brief Reduces the sampled curves to a junction graph and removes short or dangling edges.
 */
void GridLines::Simplify() {
    /*
     * The direction of emission determines traversal order at competing cycles.
     * Rebuild once in sorted arc order after all cone extensions have completed.
     */
    std::vector<uint64_t> order;
    order.reserve(labels_.size() * 2);
    for (const auto& [edge, label] : labels_) {
        if (label[3] & 1) {
            order.push_back(edge);
        }
        if (label[3] & 2) {
            order.push_back(Arc(Index(edge), Index(edge >> 32)));
        }
    }
    nodes_.clear();
    labels_.clear();
    Ring().swap(degree_);
    Ring().swap(adjacent_);
    std::sort(order.begin(), order.end());
    for (auto edge : order) {
        const Index a = Index(edge >> 32), b = Index(edge);
        graph_[a].insert(b);
        graph_[b].insert(a);
    }
    Splice(graph_);
    const auto adjacent = [&](Index a, Index b) {
        const auto it = graph_.find(a);
        return it != graph_.end() && it->second.contains(b);
    };
    const auto join = [&](Index drop, Index keep) {
        if (!adjacent(drop, keep)) {
            return;
        }
        auto& row            = graph_.at(keep);
        points_[keep]        = (points_[drop] + points_[keep]) * .5;
        const auto neighbors = graph_.at(drop);
        for (auto neighbor : neighbors) {
            if (neighbor != keep) {
                row.insert(neighbor);
                auto& links = graph_.at(neighbor);
                links.insert(keep);
                links.erase(drop);
            }
        }
        graph_.erase(drop);
        row.erase(drop);
        if (row.empty()) {
            graph_.erase(keep);
        }
    };
    const auto length = [&](Index a, Index b) { return glm::length(points_[a] - points_[b]); };
    std::map<uint64_t, double> lengths;
    double                     sum = 0;
    for (const auto& [v, neighbors] : graph_) {
        for (auto u : neighbors) {
            if (!lengths.contains(Arc(u, v))) {
                sum += lengths[Arc(v, u)] = length(v, u);
            }
        }
    }
    if (lengths.empty()) {
        return;
    }
    bool         changed   = false;
    const double threshold = .01 * (sum / lengths.size());
    for (const auto& [edge, d] : lengths) {
        if (d <= threshold) {
            join(Index(edge >> 32), Index(edge));
            changed = true;
        }
    }
    if (changed) {
        Splice(graph_);
    }
    std::vector<Triple> triangles;
    for (const auto& [a, neighbors] : graph_) {
        for (auto b : neighbors) {
            if (b <= a) {
                continue;
            }
            for (auto c : graph_.at(b)) {
                if (c > b && neighbors.contains(c)) {
                    triangles.push_back({a, b, c});
                }
            }
        }
    }
    std::sort(triangles.begin(), triangles.end());
    for (const auto& t : triangles) {
        const auto [a, b, c] = t;
        if (adjacent(a, b) && adjacent(b, c) && adjacent(c, a)) {
            const std::array<double, 3> sides{length(a, b), length(b, c), length(c, a)};
            const size_t i = std::min_element(sides.begin(), sides.end()) - sides.begin();
            join(t[i], t[(i + 1) % 3]);
        }
    }
    Ring tips;
    for (const auto& [v, neighbors] : graph_) {
        if (neighbors.size() == 1) {
            tips.push_back(v);
        }
    }
    for (auto v : tips) {
        while (graph_.contains(v) && graph_.at(v).size() == 1) {
            const auto next = *graph_.at(v).begin();
            graph_.erase(v);
            graph_.at(next).erase(v);
            v = next;
        }
    }
    if (!tips.empty()) {
        Splice(graph_);
    }
}

/**
 * @brief Searches short cycles by length and consumes corners only after checking orientation.
 * @param polygons Output oriented junction rings.
 */
void GridLines::Cells(std::vector<Ring>& polygons) const {
    std::unordered_set<uint64_t> used;
    std::set<Triple>             wedges;
    Ring                         path;
    path.reserve(7);
    const auto emit = [&]() {
        const auto            n = path.size();
        Vec                   center(0), normal(0), source(0);
        std::array<Triple, 7> keys;
        for (size_t i = 0; i < n; ++i) {
            const auto a = path[i], b = path[(i + 1) % n], c = path[(i + 2) % n];
            keys[i] = {std::min(a, c), b, std::max(a, c)};
            if (wedges.contains(keys[i])) {
                return;
            }
            center += points_[a];
            source += atlas_.mesh_.normals_[source_[a]];
        }
        center /= double(n);
        for (size_t i = 0; i < n; ++i) {
            const auto   a     = points_[path[i]];
            const auto   cross = glm::cross(points_[path[(i + 1) % n]] - a, center - a);
            const double size  = glm::length(cross);
            if (size > 0) {
                normal += cross / size;
            }
        }
        const double side = glm::dot(normal, source);
        if (!(std::abs(side) > .259 * glm::length(normal) * glm::length(source))) {
            return;
        }
        std::array<uint64_t, 7> arcs;
        for (size_t i = 0; i < n; ++i) {
            const auto a = path[i], b = path[(i + 1) % n];
            arcs[i] = side > 0 ? Arc(a, b) : Arc(b, a);
            if (used.contains(arcs[i])) {
                return;
            }
        }
        polygons.push_back(path);
        if (side < 0) {
            std::reverse(polygons.back().begin(), polygons.back().end());
        }
        wedges.insert(keys.begin(), keys.begin() + n);
        used.insert(arcs.begin(), arcs.begin() + n);
    };
    const auto walk = [&](auto&& self, size_t count) -> void {
        const auto a = path.back();
        for (auto b : graph_.at(a)) {
            if (path.size() == count) {
                if (b == path.front()) {
                    emit();
                    break;
                }
                if (count == 3) {
                    break;
                }
                continue;
            }
            if (b == path.front() && path.size() >= 4) {
                break;
            }
            if (std::find(path.begin(), path.end(), b) != path.end()) {
                continue;
            }
            if (used.contains(Arc(a, b)) && used.contains(Arc(b, a))) {
                continue;
            }
            path.push_back(b);
            self(self, count);
            path.pop_back();
        }
    };
    polygons.clear();
    for (size_t count : {4, 5, 6, 7, 3}) {
        for (const auto& row : graph_) {
            path.assign(1, row.first);
            walk(walk, count);
        }
    }
}
}
