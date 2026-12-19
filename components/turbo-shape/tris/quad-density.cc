/**
 * @file quad-density.cc
 * @brief Reduces oversampled closed islands with regularized plane quadrics before resampling.
 */

#include "quad-atlas.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <unordered_map>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {
using Point    = glm::vec3;
using Triangle = std::array<Index, 3>;

/**
 * @brief Reduces the three products in geometric axis order for reproducible ranking.
 * @param a Left vector.
 * @param b Right vector.
 * @return Scalar product.
 */
float Inner(Point a, Point b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/**
 * @brief Stores a symmetric homogeneous quadric and the total weight of its constraints.
 */
struct PlaneCost {
    /**
     * @brief Diagonal, cyclic off-diagonal, linear term, offset and weight in normalized units.
     */
    Point diagonal_{0}, cross_{0}, linear_{0};
    float offset_ = 0, weight_ = 0;

    /**
     * @brief Accumulates independent constraints without modifying their order.
     * @param q Additional plane or point cost.
     */
    void Add(const PlaneCost& q) {
        diagonal_ += q.diagonal_;
        cross_ += q.cross_;
        linear_ += q.linear_;
        offset_ += q.offset_;
        weight_ += q.weight_;
    }

    /**
     * @brief Measures the cost of moving a vertex to a fixed neighboring position.
     * @param p Proposed surviving point.
     * @return Nonnegative weight-normalized residual.
     */
    [[nodiscard]] float Evaluate(Point p) const {
        float value = offset_;
        for (int i = 0; i < 3; ++i) {
            float term = linear_[i];
            term += cross_[i] * p[(i + 1) % 3];
            term *= 2;
            term += diagonal_[i] * p[i];
            value += term * p[i];
        }
        return weight_ > 0 ? std::abs(value) * (1.f / weight_) : 0.f;
    }
};

/**
 * @brief Determines whether the given collapse would invert or nearly fold a surviving triangle.
 * @param p Fixed normalized coordinates.
 * @param parent Representatives already selected in this batch.
 * @param triangles Opposite sides in the vertex fan.
 * @param from Point being removed.
 * @param to Surviving point.
 * @return True if any surviving side turns its triangle too far.
 */
bool Folds(
    std::span<const Point>                p,
    std::span<const Index>                parent,
    std::span<const std::array<Index, 2>> triangles,
    Index                                 from,
    Index                                 to) {
    for (auto side : triangles) {
        const auto a = parent[side[0]], b = parent[side[1]];
        if (a == b || a == to || b == to) {
            continue;
        }
        const auto d = p[b] - p[a], n = glm::cross(d, p[from] - p[a]),
                   m = glm::cross(d, p[to] - p[a]);
        if (Inner(n, m) <= .25f * std::sqrt(Inner(n, n) * Inner(m, m))) {
            return true;
        }
    }
    return false;
}
}

/**
 * @brief Applies batched endpoint contractions with stronger regularization at sharp creases.
 * @param source Prepared, closed triangular input.
 * @param faces Triangle numbers of one island in traversal order.
 * @param goal Desired triangle count for the preliminary reduction.
 * @param reduced Destination for first-use ordered, provisional triangles.
 * @return True if the reduction made progress.
 */
bool Atlas::Thin(const Field& source, std::span<const Index> faces, size_t goal, Field& reduced) {
    if (faces.empty() || goal >= faces.size()) {
        return false;
    }
    std::vector<Index>         remap(source.points_.size(), UINT32_MAX);
    std::vector<Vec>           original;
    std::vector<unsigned char> priority;
    std::vector<Triangle>      cells;
    Vec                        low = source.points_[source.corners_[3 * faces.front()]], high = low;
    for (auto f : faces) {
        Triangle row;
        for (Index k = 0; k < 3; ++k) {
            const auto edge = 3 * f + k, v = source.corners_[edge];
            if (remap[v] == UINT32_MAX) {
                remap[v]     = Index(original.size());
                const auto p = source.points_[v];
                low          = glm::min(low, p);
                high         = glm::max(high, p);
                original.push_back(p);
                priority.push_back(0);
            }
            row[k] = remap[v];
            if (glm::dot(source.normals_[f], source.normals_[source.twin_[edge] / 3]) <= 0) {
                priority[row[k]] = 1;
            }
        }
        cells.push_back(row);
    }

    /*
     * Center in double precision before casting. Evaluate the contraction
     * costs in a unit box and keep the original coordinates for output.
     */
    const auto  center = (low + high) * .5;
    const auto  span   = Point(high - center) - Point(low - center);
    const float extent = std::max({span.x, span.y, span.z});
    if (!(extent > 0 && std::isfinite(extent))) {
        return false;
    }
    const auto         n = original.size();
    std::vector<Point> p(n);
    for (Index i = 0; i < n; ++i) {
        p[i] = (Point(original[i] - center) - Point(low - center)) * (1.f / extent);
    }
    std::vector<PlaneCost> costs(n);
    for (const auto& row : cells) {
        const auto  a      = p[row[0]];
        auto        normal = glm::cross(p[row[1]] - a, p[row[2]] - a);
        const float area   = std::sqrt(Inner(normal, normal));
        if (!(area > 0)) {
            return false;
        }
        normal /= area;
        const auto      weight = std::sqrt(area), d = -Inner(a, normal);
        const Point     scaled = normal * weight;
        const PlaneCost face{
            normal * scaled,
            Point(normal.x * scaled.y, normal.y * scaled.z, normal.x * scaled.z),
            normal * (d * weight),
            d * (d * weight),
            weight};
        for (auto v : row) {
            costs[v].Add(face);
        }
    }
    for (Index i = 0; i < n; ++i) {
        const auto weight = costs[i].weight_ * (priority[i] ? 1.f : .1f);
        costs[i].Add({Point(weight), Point(0), -p[i] * weight, Inner(p[i], p[i]) * weight, weight});
    }

    /*
     * A stable exponent and mantissa bucket order preserves the original
     * face traversal for ties. Only independent edges may share a batch.
     */
    std::vector<Index>                             parent(n);
    std::vector<unsigned char>                     busy(n);
    std::vector<std::vector<std::array<Index, 2>>> fans(n);
    using Choice = std::pair<float, std::array<Index, 2>>;
    std::vector<Choice> choices, ordered;
    choices.reserve(3 * cells.size() / 2);
    constexpr size_t kBins  = 2560;
    const auto       bucket = [](float cost) {
        return std::min(kBins - 1, size_t(std::bit_cast<uint32_t>(cost) >> 19));
    };
    float previous = 0;
    while (cells.size() > goal) {
        std::iota(parent.begin(), parent.end(), 0u);
        std::fill(busy.begin(), busy.end(), 0);
        for (auto& fan : fans) {
            fan.clear();
        }
        choices.clear();
        std::array<size_t, kBins + 1> offsets{};
        for (const auto& row : cells) {
            for (Index k = 0; k < 3; ++k) {
                const auto a = row[k], b = row[(k + 1) % 3];
                fans[a].push_back({b, row[(k + 2) % 3]});
                if (a <= b) {
                    continue;
                }
                const auto  ab = costs[a].Evaluate(p[b]), ba = costs[b].Evaluate(p[a]);
                const float value = std::min(ab, ba);
                ++offsets[1 + bucket(value)];
                choices.push_back({
                    value, {ba < ab ? b : a, ba < ab ? a : b}
                });
            }
        }
        std::partial_sum(offsets.begin(), offsets.end(), offsets.begin());
        ordered.resize(choices.size());
        for (const auto& candidate : choices) {
            ordered[offsets[bucket(candidate.first)]++] = candidate;
        }
        const auto needed = cells.size() - goal;
        size_t     rank = needed / 2, removed = 0;
        for (const auto& [value, edge] : ordered) {
            if (removed >= needed) {
                break;
            }
            if (rank < ordered.size() && removed > needed / 6 && value > previous &&
                value > ordered[rank].first * 1.5f) {
                break;
            }
            const auto [from, to] = edge;
            if (busy[from] || busy[to]) {
                continue;
            }
            if (Folds(p, parent, fans[from], from, to)) {
                ++rank;
                continue;
            }
            busy[from] = busy[to] = 1;
            parent[from]          = to;
            costs[to].Add(costs[from]);
            previous = std::max(previous, value);
            removed += 2;
        }
        if (!removed) {
            break;
        }
        std::erase_if(cells, [&](Triangle& row) {
            for (auto& v : row) {
                v = parent[v];
            }
            return row[0] == row[1] || row[1] == row[2] || row[2] == row[0];
        });
    }
    if (cells.empty() || cells.size() >= faces.size()) {
        return false;
    }
    reduced = {};
    remap.assign(n, UINT32_MAX);
    for (const auto& row : cells) {
        for (auto v : row) {
            if (remap[v] == UINT32_MAX) {
                remap[v] = Index(reduced.points_.size());
                reduced.points_.push_back(original[v]);
            }
            reduced.corners_.push_back(remap[v]);
        }
    }
    return true;
}
}
