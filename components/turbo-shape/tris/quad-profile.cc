/**
 * @file quad-profile.cc
 * @brief Recovers consistent cross sections from triangle connectivity between two poles.
 */

#include "quad-resample.h"

#include "soup/soup.h"
#include "tessellation/quad-split.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {

/**
 * @brief Verifies a complete sequence of simple rings and aligns their longitudinal seams.
 * @param field Source triangles with consistent winding.
 * @param rings Flattened ring vertices including the two repeated pole rows.
 * @param arc Accumulated mean distances between successive rows.
 * @param average Average perimeter of the interior rings.
 * @return False for a branching fan, unequal ring lengths or a disconnected component.
 */
bool TraceProfile(
    const Field&         field,
    std::vector<Index>&  rings,
    std::vector<double>& arc,
    double&              average) {
    const auto& ids = field.corners_;
    const auto& p   = field.points_;

    std::vector<std::vector<Index>> adj(p.size());
    for (Index e = 0; e < ids.size(); ++e) {
        adj[ids[e]].push_back(ids[Next(e)]);
    }
    std::vector<Index> poles;
    for (Index i = 0; i < p.size(); ++i) {
        if (adj[i].size() >= 10) {
            poles.push_back(i);
        }
    }
    if (poles.size() != 2 || adj[poles[0]].size() != adj[poles[1]].size()) {
        return false;
    }
    const auto width = Index(adj[poles[0]].size());
    if ((p.size() - 2) % width) {
        return false;
    }
    const auto height = Index((p.size() - 2) / width + 1);
    if (height < 4) {
        return false;
    }

    /*
     * Hop distance from the first pole must increase by one per strip.
     * The triangle on the far side of a transverse edge gives its winding.
     */
    std::vector<Index> depth(p.size(), UINT32_MAX), next(p.size(), UINT32_MAX), queue{poles[0]};
    depth[poles[0]] = 0;
    for (size_t i = 0; i < queue.size(); ++i) {
        const auto v = queue[i];
        for (auto w : adj[v]) {
            if (depth[w] == UINT32_MAX) {
                depth[w] = depth[v] + 1;
                queue.push_back(w);
            }
        }
    }
    if (queue.size() != p.size() || depth[poles[1]] != height) {
        return false;
    }
    for (Index e = 0; e < ids.size(); ++e) {
        const auto v = ids[e], w = ids[Next(e)], c = ids[Next(Next(e))];
        if (depth[v] == depth[w] && depth[c] == depth[v] + 1) {
            if (next[v] != UINT32_MAX) {
                return false;
            }
            next[v] = w;
        }
    }

    rings.resize(size_t(width) * (height + 1));
    std::vector<unsigned char> seen(p.size());
    std::fill_n(rings.begin(), width, poles[0]);
    std::fill_n(rings.begin() + height * width, width, poles[1]);
    arc.resize(height + 1);
    average = 0;
    for (Index j = 1; j < height; ++j) {
        auto  first    = rings.begin() + j * width;
        auto  previous = first - width;
        Index head     = UINT32_MAX;
        for (auto v : adj[*previous]) {
            if (depth[v] == j) {
                head = v;
                break;
            }
        }
        auto v = head;
        for (Index i = 0; i < width; ++i) {
            if (v == UINT32_MAX || seen[v] || depth[v] != j) {
                return false;
            }
            seen[v]  = 1;
            first[i] = v;
            v        = next[v];
        }
        if (v != head) {
            return false;
        }

        /*
         * Retain the cyclic order. Of the adjacent starts, choose the
         * one minimizing total travel between the two profile rings.
         */
        if (j > 1) {
            double best  = std::numeric_limits<double>::infinity();
            Index  start = 0;
            for (Index k = 0; k < width; ++k) {
                if (std::find(adj[*previous].begin(), adj[*previous].end(), first[k]) ==
                    adj[*previous].end()) {
                    continue;
                }
                double total = 0;
                for (Index i = 0; i < width; ++i) {
                    total += glm::length(p[previous[i]] - p[first[(i + k) % width]]);
                }
                if (total < best) {
                    best  = total;
                    start = k;
                }
            }
            std::rotate(first, first + start, first + width);
        }
        for (Index i = 0; i < width; ++i) {
            average += glm::length(p[first[i]] - p[first[(i + 1) % width]]);
        }
    }
    average /= height - 1;
    for (Index j = 1; j <= height; ++j) {
        double length = 0;
        for (Index i = 0; i < width; ++i) {
            length += glm::length(p[rings[j * width + i]] - p[rings[(j - 1) * width + i]]);
        }
        if (!(length > 0)) {
            return false;
        }
        arc[j] = arc[j - 1] + length / width;
    }

    return average > 0 && std::isfinite(average) && std::isfinite(arc.back());
}

}

/**
 * @brief Samples an annular chart and two square caps using the same contour indices.
 * @param field Unconstrained closed source.
 * @param source Projection tree for the actual input triangles.
 * @param limit Upper face budget across the band and both caps.
 * @param density Multiplier for circumferential resolution.
 * @param domain Shared vertices of the new grid.
 * @return Quad rings or an empty vector when the graph is not a two-pole profile.
 */
std::vector<Quad> ProfileGrid(
    const Field&             field,
    const TriangleProjector& source,
    size_t                   limit,
    double                   density,
    Field&                   domain) {
    if (limit < 32 || !field.constraints_.empty() ||
        field.normals_.size() + 4 != 2 * field.points_.size()) {
        return {};
    }
    const auto&         p = field.points_;
    std::vector<Index>  rings;
    std::vector<double> arc;
    double              average = 0;
    if (!TraceProfile(field, rings, arc, average)) {
        return {};
    }

    /*
     * A square cap with k intervals on each side meets 4k longitudinal
     * tracks. Count both k by k caps before allocating complete rows.
     */
    const auto   width = Index(rings.size() / arc.size()), height = Index(arc.size() - 1);
    const double ideal   = std::sqrt(limit * average / arc.back());
    const Index  k       = Index(std::clamp(
        std::round(ideal * .25 * density), 2., std::floor(std::sqrt(double(limit) / 8))));
    const Index  columns = 4 * k, rows = Index((limit - 2 * k * k) / columns);
    const double cap = k * .48, length = rows + 2 * cap;
    const auto   sample = [&](double turn, double at) {
        const auto angle = turn * width;
        const auto a = Index(std::floor(angle)) % width, b = (a + 1) % width;
        const auto x = at * arc.back() / length;
        auto       j = Index(std::upper_bound(arc.begin() + 1, arc.end() - 1, x) - arc.begin() - 1);
        if (j >= height) {
            j = height - 1;
        }
        auto get = [&](Index row) {
            return glm::mix(
                p[rings[row * width + a]], p[rings[row * width + b]], angle - std::floor(angle));
        };
        const auto point = glm::mix(get(j), get(j + 1), (x - arc[j]) / (arc[j + 1] - arc[j]));
        const auto index = Index(domain.points_.size());
        domain.points_.push_back(source.Project(point));
        return index;
    };
    domain.spacing_.push_back(arc.back());
    std::vector<Quad> cells;
    cells.reserve(limit);
    domain.points_.reserve(limit + 2);
    for (Index j = 0; j <= rows; ++j) {
        for (Index i = 0; i < columns; ++i) {
            sample(double(i) / columns, j + cap);
            if (j < rows) {
                const Index a = j * columns + i, b = j * columns + (i + 1) % columns;
                cells.push_back({a, b, b + columns, a + columns});
            }
        }
    }

    /*
     * Map each concentric square to an arc-length contour. The boundary
     * is shared with the band, and each end has only four corner poles.
     */
    for (bool top : {false, true}) {
        std::vector<Index> grid((k + 1) * (k + 1));
        for (Index j = 0; j <= k; ++j) {
            for (Index i = 0; i <= k; ++i) {
                const double x = 2. * i / k - 1., y = 2. * j / k - 1.,
                             r = std::max(std::abs(x), std::abs(y));
                const double u = r == 0    ? 0
                                 : y == -r ? .5 * (1. + x / r)
                                 : x == r  ? 1.5 + .5 * y / r
                                 : y == r  ? 2.5 - .5 * x / r
                                           : 3.5 - .5 * y / r;
                const Index  a = j * (k + 1) + i;
                grid[a] = r == 1 ? (top ? rows * columns : 0) + Index(std::round(k * u)) % columns
                                 : sample(u * .25, top ? length - r * cap : r * cap);
                if (i && j) {
                    Quad q{grid[a - k - 2], grid[a - k - 1], grid[a], grid[a - 1]};
                    if (!top) {
                        std::swap(q[1], q[3]);
                    }
                    cells.push_back(q);
                }
            }
        }
    }
    return cells;
}

/**
 * @brief Matches the signed volume of a resampled scan before checking its final shape.
 * @param source Complete oriented input triangles.
 * @param output Independent quad positions, modified only for a small correction.
 * @param limit Maximum admissible fractional change of length.
 */
void MatchSignedVolume(const TriangleProjector& source, Soup& output, double limit) {
    const Vec  center = .5 * (source.Extents().low_ + source.Extents().high_);
    const auto volume = [&](Vec a, Vec b, Vec c) {
        return glm::dot(a - center, glm::cross(b - center, c - center));
    };
    double reference = 0, result = 0;
    for (size_t i = 0; i < source.Count(); ++i) {
        const auto p = source.Face(i);
        reference += volume(p[0], p[1], p[2]);
    }
    auto       points  = output.Vertices().View();
    const auto indices = output.FacesIndices().View();
    for (size_t i = 0; i < indices.size(); i += 4) {
        const auto* f = indices.data() + i;
        Index       split[6];
        if (SplitQuad(points[f[0]], points[f[1]], points[f[2]], points[f[3]], f, split) != 6) {
            return;
        }
        for (int j : {0, 3}) {
            result += volume(points[split[j]], points[split[j + 1]], points[split[j + 2]]);
        }
    }
    if (!result) {
        return;
    }
    const auto scale = std::cbrt(reference / result);
    if (std::abs(scale - 1.) < limit) {
        for (auto& point : points) {
            point = glm::vec3(center + scale * (Vec(point) - center));
        }
    }
}
}
