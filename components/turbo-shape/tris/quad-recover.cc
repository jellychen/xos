/**
 * @file quad-recover.cc
 * @brief Recovers coherent edge loops before changing the sampling resolution.
 */

#include "quad-field.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <utility>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {

namespace {

/**
 * @brief Walks the next outgoing edge of an interior fan.
 * @param field Oriented triangle adjacency.
 * @param edge Current outgoing edge.
 * @return Next outgoing edge or the invalid sentinel at a boundary.
 */
Index Around(const Field& field, Index edge) {
    const auto side = Next(Next(edge));
    return field.twin_[side] == side ? UINT32_MAX : field.twin_[side];
}

/**
 * @brief Measures perpendicularity at all four corners, independently of diagonal length.
 * @param field Triangle surface.
 * @param e Shared diagonal.
 * @param cell Four perimeter vertices in winding order.
 * @return Positive priority for compatible cells, zero for a fold.
 */
double Priority(const Field& field, Index e, const Quad& cell) {
    const auto   g         = field.twin_[e] / 3;
    const auto&  normal    = field.normals_[e / 3];
    const double alignment = glm::dot(normal, field.normals_[g]);
    if (alignment < .5) {
        return 0;
    }
    const Vec n    = glm::normalize(normal + field.normals_[g]);
    double    sine = 1, low = std::numeric_limits<double>::max(), high = 0;
    for (size_t j = 0; j < 4; ++j) {
        const Vec    p       = field.points_[cell[j]];
        const Vec    a       = field.points_[cell[(j + 1) % 4]] - p;
        const Vec    b       = field.points_[cell[(j + 3) % 4]] - p;
        const double squared = glm::dot(a, a);
        low                  = std::min(low, squared);
        high                 = std::max(high, squared);
        sine = std::min(sine, glm::dot(n, glm::cross(a, b)) / std::sqrt(squared * glm::dot(b, b)));
    }
    return sine > .12 ? sine + .1 * alignment + .025 * std::sqrt(low / high) : 0;
}

/**
 * @brief Gets the perimeter of two triangles after dissolving their diagonal.
 * @param field Original corner graph.
 * @param edge Shared edge.
 * @return Four cyclic corner indices.
 */
Quad Perimeter(const Field& field, Index edge) {
    const auto  twin = field.twin_[edge];
    const auto& c    = field.corners_;
    return {c[edge], c[Next(Next(twin))], c[twin], c[Next(Next(edge))]};
}

/**
 * @brief Searches an alternating forest with contraction of odd dual cycles.
 * @param field Triangle graph with crease edges excluded from pairing.
 * @param seed Unpaired triangle at the root of the alternating tree.
 * @param match Current diagonal halfedge per triangle, changed only on success.
 * @return True if one additional pair was found through a contracted cycle.
 */
bool Augment(const Field& field, Index seed, std::vector<Index>& match) {
    const auto                 size = match.size();
    const auto&                twin = field.twin_;
    std::vector<Index>         root(size), parent(size, UINT32_MAX), active{seed};
    std::vector<unsigned char> outer(size), path(size), cycle(size);
    std::iota(root.begin(), root.end(), 0u);
    outer[seed]         = 1;
    const auto neighbor = [&](Index edge) {
        return edge == UINT32_MAX ? UINT32_MAX : twin[edge] / 3;
    };
    const auto up = [&](Index v) {
        const Index partner = neighbor(match[v]);
        return root[neighbor(parent[partner])];
    };
    const auto ancestor = [&](Index a, Index b) {
        std::fill(path.begin(), path.end(), 0);
        for (a = root[a];; a = up(a)) {
            path[a] = 1;
            if (match[a] == UINT32_MAX) {
                break;
            }
        }
        b = root[b];
        while (!path[b]) {
            b = up(b);
        }
        return b;
    };
    /*
     * Parent arcs face the tree root. Reverse the odd side of each
     * cycle so a path entering any member can leave through its base.
     */
    const auto mark = [&](Index v, Index edge, Index base) {
        while (root[v] != base) {
            const Index other = neighbor(match[v]);
            cycle[root[v]] = cycle[root[other]] = 1;
            parent[v]                           = edge;
            edge                                = twin[parent[other]];
            v                                   = edge / 3;
        }
    };
    for (size_t i = 0; i < active.size(); ++i) {
        const Index f = active[i];
        for (Index e = 3 * f; e < 3 * f + 3; ++e) {
            const Index g = neighbor(e);
            if (root[f] == root[g] || match[f] == e || field.fixed_[e] ||
                !Priority(field, e, Perimeter(field, e))) {
                continue;
            }
            if (outer[g]) {
                const Index base = ancestor(f, g);
                std::fill(cycle.begin(), cycle.end(), 0);
                mark(f, e, base);
                mark(g, twin[e], base);
                for (Index j = 0; j < size; ++j) {
                    if (cycle[root[j]]) {
                        root[j] = base;
                        if (!outer[j]) {
                            outer[j] = 1;
                            active.push_back(j);
                        }
                    }
                }
            } else if (parent[g] == UINT32_MAX) {
                parent[g]        = twin[e];
                const Index next = neighbor(match[g]);
                if (next == UINT32_MAX) {
                    for (Index v = g; v != UINT32_MAX;) {
                        const auto edge = parent[v], other = neighbor(edge);
                        const auto previous = neighbor(match[other]);
                        match[other]        = twin[edge];
                        match[v]            = edge;
                        v                   = previous;
                    }
                    return true;
                }
                outer[next] = 1;
                active.push_back(next);
            }
        }
    }
    return false;
}

}

/**
 * @brief Collapses only interior flat stars contained in a single original triangle.
 * @return True if the point and corner arrays were compacted.
 */
bool Field::RemoveStars() {
    std::vector<Index> head(points_.size()), degree(points_.size());
    for (Index i = 0; i < corners_.size(); ++i) {
        const auto v = corners_[i];
        head[v]      = i;
        ++degree[v];
    }
    std::vector<unsigned char> removed(normals_.size());
    size_t                     count = 0;
    for (Index i = 0; i < degree.size(); ++i) {
        if (degree[i] != 3) {
            continue;
        }
        const Index a = head[i], b = Around(*this, a);
        if (b == UINT32_MAX) {
            continue;
        }
        const Index c = Around(*this, b);
        if (c == UINT32_MAX || Around(*this, c) != a || removed[a / 3] || removed[b / 3] ||
            removed[c / 3] || fixed_[a] || fixed_[b] || fixed_[c]) {
            continue;
        }
        const Vec x = points_[corners_[Next(a)]], y = points_[corners_[Next(b)]],
                  z    = points_[corners_[Next(c)]];
        const Vec    n = glm::cross(y - x, z - x);
        const double extent =
            std::max({glm::length(y - x), glm::length(z - x), glm::length(z - y)});
        /*
         * Interior samples were rounded independently to float. A thin wall
         * far from the origin can have more than one local ulp of drift.
         */
        const double roundoff =
            2. * std::numeric_limits<float>::epsilon() * glm::length(points_[i]);
        const double tolerance = std::max(1.e-6 * extent, std::min(1.e-4 * extent, roundoff));
        if (!(glm::dot(n, normals_[a / 3]) > 0 && glm::dot(n, normals_[b / 3]) > 0 &&
              glm::dot(n, normals_[c / 3]) > 0 &&
              std::abs(glm::dot(points_[i] - x, n)) <= tolerance * glm::length(n))) {
            continue;
        }

        /*
         * Reuse the first triangle's slot. Its outer edge stays in the
         * original winding, so replacing the center closes the perimeter.
         */
        corners_[a]    = corners_[Next(c)];
        removed[a / 3] = 2;
        removed[b / 3] = removed[c / 3] = 1;
        degree[i]                       = 0;
        ++count;
    }
    if (!count) {
        return false;
    }
    Index vertices = 0, corners = 0;
    for (Index i = 0; i < points_.size(); ++i) {
        if (degree[i]) {
            head[i]             = vertices;
            points_[vertices++] = points_[i];
        }
    }
    for (Index i = 0; i < corners_.size(); ++i) {
        if (removed[i / 3] != 1) {
            corners_[corners++] = head[corners_[i]];
        }
    }
    for (auto& [a, b] : guides_) {
        a = head[a];
        b = head[b];
    }
    points_.resize(vertices);
    corners_.resize(corners);
    return true;
}

/**
 * @brief Pairs right-angled cells first and avoids artificial seams on periodic grids.
 * @return Recovered lattice or an empty vector when a residual triangle remains.
 */
std::vector<Quad> Field::Recover() {
    if (normals_.size() % 2) {
        return {};
    }
    std::vector<std::pair<double, Index>> candidates;
    candidates.reserve(normals_.size());
    for (Index i = 0; i < corners_.size(); ++i) {
        if (i >= twin_[i] || fixed_[i]) {
            continue;
        }
        const double score = Priority(*this, i, Perimeter(*this, i));
        if (score > 0) {
            candidates.emplace_back(-score, i);
        }
    }
    std::sort(candidates.begin(), candidates.end());
    std::vector<Index> match(normals_.size(), UINT32_MAX);
    for (const auto& entry : candidates) {
        const auto a = entry.second, b = twin_[a];
        if (match[a / 3] == UINT32_MAX && match[b / 3] == UINT32_MAX) {
            match[a / 3] = a;
            match[b / 3] = b;
        }
    }

    /*
     * Repair greedy breaks on even paths and rings by alternating matched
     * and unused edges. Restrict the search to the two incident triangles
     * of each existing pair, avoiding a global flow solve for regular input.
     */
    std::vector<Index> visited(match.size(), UINT32_MAX), parent(match.size()), queue;
    for (Index seed = 0; seed < match.size(); ++seed) {
        if (match[seed] != UINT32_MAX) {
            continue;
        }
        queue.assign(1, seed);
        visited[seed] = seed;
        for (size_t local = 0; local < queue.size() && match[seed] == UINT32_MAX; ++local) {
            const Index f = queue[local];
            for (Index a = f * 3; a < f * 3 + 3; ++a) {
                const auto b = twin_[a], g = b / 3;
                if (a == b || fixed_[a] || visited[g] == seed ||
                    !Priority(*this, a, Perimeter(*this, a))) {
                    continue;
                }
                if (match[g] == UINT32_MAX) {
                    Index edge = a;
                    for (;;) {
                        const auto other = twin_[edge];
                        match[edge / 3]  = edge;
                        match[other / 3] = other;
                        if (edge / 3 == seed) {
                            break;
                        }
                        edge = parent[edge / 3];
                    }
                    break;
                }
                const auto next = twin_[match[g]] / 3;
                if (visited[next] != seed) {
                    visited[g] = visited[next] = seed;
                    parent[next]               = a;
                    queue.push_back(next);
                }
            }
        }
        if (match[seed] == UINT32_MAX && !Augment(*this, seed, match)) {
            return {};
        }
    }
    std::vector<Quad> cells;
    cells.reserve(match.size() / 2);
    for (auto edge : match) {
        if (edge < twin_[edge]) {
            cells.push_back(Perimeter(*this, edge));
        }
    }
    return cells;
}

}
