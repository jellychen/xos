/**
 * @file exterior-fill.cc
 * @brief Exterior flood fill on vertical runs, with no dense bounding-box allocation.
 */
#include "distance-grid.h"

#include <algorithm>
#include <cmath>

#include <numeric>
#include <glm/geometric.hpp>
#include <glm/common.hpp>

namespace XOS::TS::Detail {
namespace {
using Key   = DistanceGrid::Key;
using Cuts  = std::unordered_map<Key, std::vector<int>>;
using Point = glm::dvec3;

/** @brief Half-open coverage gives a shared edge one owner regardless of the input winding. */
bool CoversEdge(Point a, Point b, int x, int y) {
    const auto   e    = b - a;
    const double turn = e.x * (y - a.y) - e.y * (x - a.x);
    return turn > 0 || (turn == 0 && (e.y > 0 || (e.y == 0 && e.x < 0)));
}

/**
 * @brief Record each cut lattice edge by its lower endpoint.
 * @details Rays are permuted onto Z. A hit at integer depth blocks the edge ending there.
 */
void BlockEdges(Cuts& cuts, const Triangle3& triangle, int axis) {
    const int  i = (axis + 1) % 3, j = (axis + 2) % 3;
    const auto project = [&](Point p) { return Point(p[i], p[j], p[axis]); };
    const auto a       = project(triangle[0]);
    auto       b = project(triangle[1]), c = project(triangle[2]);
    const auto normal = glm::cross(b - a, c - a);
    if (normal.z == 0) {
        return;
    }
    if (normal.z < 0) {
        std::swap(b, c);
    }
    const auto lo = glm::ceil(glm::min(a, glm::min(b, c)));
    const auto hi = glm::floor(glm::max(a, glm::max(b, c)));
    for (int x = int(lo.x); x <= hi.x; ++x) {
        for (int y = int(lo.y); y <= hi.y; ++y) {
            if (!CoversEdge(a, b, x, y) || !CoversEdge(b, c, x, y) || !CoversEdge(c, a, x, y)) {
                continue;
            }
            const double depth = a.z - ((x - a.x) * normal.x + (y - a.y) * normal.y) / normal.z;
            Lattice      p;
            p[i]    = x;
            p[j]    = y;
            p[axis] = int(std::ceil(depth)) - 1;
            cuts[DistanceGrid::Column(p.x, p.y)].push_back(p.z);
        }
    }
}
}

/**
 * @brief Find all intervals reachable from outside, ignoring the supplied normals.
 * @details An interval spans consecutive lattice points between vertical cuts. Overlapping
 * intervals in neighboring columns are connected if any shared row has an unblocked edge.
 * All unbounded runs share root zero. Work scales with cuts, including for distant parts.
 */
bool DistanceGrid::FillExterior(const std::vector<Triangle3>& triangles) {
    std::array<Cuts, 3> edges;
    for (const auto& triangle : triangles) {
        for (int axis = 0; axis < 3; ++axis) {
            BlockEdges(edges[axis], triangle, axis);
        }
    }
    for (auto& cuts : edges) {
        for (auto& [key, depths] : cuts) {
            std::sort(depths.begin(), depths.end());
            depths.erase(std::unique(depths.begin(), depths.end()), depths.end());
        }
    }

    const auto&                     vertical = edges[2];
    std::unordered_map<Key, size_t> base;
    base.reserve(vertical.size());
    size_t count = 1;
    for (const auto& [key, depths] : vertical) {
        base.emplace(key, count);
        count += depths.size() - 1;
    }
    if (count == 1) {
        return false;
    }
    std::vector<size_t> parent(count);
    std::iota(parent.begin(), parent.end(), size_t(0));
    const auto root = [&](size_t id) {
        while (parent[id] != id) {
            parent[id] = parent[parent[id]];
            id         = parent[id];
        }
        return id;
    };
    const std::vector<int> empty;
    const auto             lookup = [&](const Cuts& cuts, Key key) -> const std::vector<int>& {
        const auto it = cuts.find(key);
        return it == cuts.end() ? empty : it->second;
    };
    for (const auto& [key, a] : vertical) {
        if (a.size() < 2) {
            continue;
        }
        const auto first = base.at(key);
        for (int axis = 0; axis < 2; ++axis) {
            for (int step : {-1, 1}) {
                auto p = Position(key, 0);
                p[axis] += step;
                const auto  k      = Column(p.x, p.y);
                const auto& b      = lookup(vertical, k);
                const auto& walls  = lookup(edges[axis], step > 0 ? key : k);
                const auto  second = b.size() < 2 ? 0 : base.at(k);
                size_t      run    = 0;
                auto        wall   = walls.begin();
                for (size_t n = 1; n < a.size(); ++n) {
                    int low = a[n - 1] + 1;
                    while (low <= a[n]) {
                        while (run < b.size() && b[run] < low) {
                            ++run;
                        }
                        const int  high    = run == b.size() ? a[n] : std::min(a[n], b[run]);
                        const bool outside = run == 0 || run == b.size();
                        if (outside || step > 0) {
                            while (wall != walls.end() && *wall < low) {
                                ++wall;
                            }
                            int z = low;
                            while (wall != walls.end() && *wall == z && z <= high) {
                                ++wall;
                                ++z;
                            }
                            if (z <= high) {
                                const auto left  = root(first + n - 1);
                                const auto right = outside ? 0 : root(second + run - 1);
                                parent[std::max(left, right)] = std::min(left, right);
                            }
                        }
                        low = high + 1;
                    }
                }
            }
        }
    }

    bool enclosed = false;
    for (auto& [key, line] : lines_) {
        const auto& cuts = lookup(vertical, key);
        if (cuts.size() < 2) {
            continue;
        }
        const auto first = base.at(key);
        size_t     run   = 0;
        for (auto& [z, value] : line) {
            while (run < cuts.size() && cuts[run] < z) {
                ++run;
            }
            if (run > 0 && run < cuts.size() && root(first + run - 1) != 0) {
                value    = -std::max(value, spacing_ * 1.e-5f);
                enclosed = true;
            }
        }
    }
    return enclosed;
}
}
