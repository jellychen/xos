/**
 * @file corner-normals.cc
 * @brief Reduces angle-weighted normals in source order over independent vertex fans.
 */

#include "corner-normals.h"

#include "base/parallel/parallel.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <numbers>
#include <numeric>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail {

namespace {

using Vec   = glm::vec3;
using Index = uint32_t;

/**
 * @brief Normalizes a direction and handles cancellation in a folded fan.
 * @param normal Area or angle-weighted normal.
 * @param fallback Result for an unstable or empty sum.
 * @return Unit vector or the explicit fallback.
 */
Vec Unit(Vec normal, Vec fallback) {
    const float length = glm::dot(normal, normal);
    return length > 1e-30f && std::isfinite(length) ? normal * glm::inversesqrt(length) : fallback;
}

/**
 * @brief Evaluates a triangle corner without changing float operation order.
 * @param points Source vertex positions.
 * @param indices Original triangle index stream.
 * @param i Corner index in the stream.
 * @return Interior angle in radians.
 */
float Angle(std::span<const Vec> points, std::span<const Index> indices, Index i) {
    const auto center = points[indices[i]];
    const auto a      = points[indices[i % 3 == 2 ? i - 2 : i + 1]] - center;
    const auto b      = points[indices[i % 3 == 0 ? i + 2 : i - 1]] - center;
    const auto sine = glm::length(glm::cross(a, b)), cosine = glm::dot(a, b);
    if (sine > 0.0f && std::isfinite(sine) && std::isfinite(cosine)) {
        return std::atan2(sine, cosine);
    }

    /*
     * Squaring an area vector can underflow even for a right angle. Recover
     * the edge differences before rounding for very small or very large meshes.
     */
    const auto u = glm::dvec3(points[indices[i % 3 == 2 ? i - 2 : i + 1]]) - glm::dvec3(center);
    const auto v = glm::dvec3(points[indices[i % 3 == 0 ? i + 2 : i - 1]]) - glm::dvec3(center);
    return static_cast<float>(std::atan2(glm::length(glm::cross(u, v)), glm::dot(u, v)));
}

/**
 * @brief Mixes the three exact coordinate words after canonicalizing signed zero.
 * @param point Vertex in the input coordinate system.
 * @return Initial hash for linear probing.
 */
uint32_t PositionHash(const Vec& point) noexcept {
    uint32_t hash = 0x9e3779b9u;
    for (int axis = 0; axis < 3; ++axis) {
        const uint32_t bits = point[axis] == 0.0f ? 0 : std::bit_cast<uint32_t>(point[axis]);
        hash                = std::rotl(hash ^ bits, 11) * 0x85ebca6bu;
    }
    hash ^= hash >> 16;
    hash *= 0xc2b2ae35u;
    return hash ^ (hash >> 13);
}

/**
 * @brief Stores both neighbor groups and the local disjoint-set state for a corner.
 */
struct FanCorner {
    /**
     * @brief Global corner index and adjacent position groups.
     */
    Index id_, from_, to_;

    /**
     * @brief Local parent and first-seen cluster label.
     */
    Index parent_, label_;
};

/**
 * @brief Follows local parent links with path halving.
 * @param fan Corners incident at one position.
 * @param id Local corner index.
 * @return Representative of this connected crease group.
 */
Index Root(FanCorner* fan, Index id) {
    while (fan[id].parent_ != id) {
        id = fan[id].parent_ = fan[fan[id].parent_].parent_;
    }
    return id;
}

/**
 * @brief Partitions a position by mesh-edge connectivity and the crease threshold.
 * @param fan Corners in original traversal order.
 * @param size Number of incident corners.
 * @param directions Normalized triangle directions.
 * @param cosine Minimum dot product for merging.
 * @param labels Destination for per-corner relative output indices.
 * @return Number of independent output normals.
 */
Index Partition(
    FanCorner*           fan,
    Index                size,
    std::span<const Vec> directions,
    float                cosine,
    Index*               labels) {
    if (size <= 1) {
        return size;
    }

    /*
     * Ordinary valences fit entirely in the local array. Compare neighbors before
     * reading the more distant normals, touching only faces sharing an edge.
     */
    Index      components = size;
    const auto join       = [&](Index i, Index j) {
        const auto a = directions[fan[i].id_ / 3];
        const auto b = directions[fan[j].id_ / 3];
        if (glm::dot(a, b) + 1e-6f >= cosine) {
            const auto x = Root(fan, i), y = Root(fan, j);
            if (x != y) {
                fan[x].parent_ = y;
                --components;
            }
        }
    };
    if (size <= 16) {
        for (Index i = 1; i < size; ++i) {
            const auto x = fan[i].from_, y = fan[i].to_;
            for (Index j = 0; j < i; ++j) {
                if (x == fan[j].from_ || x == fan[j].to_ || y == fan[j].from_ || y == fan[j].to_) {
                    join(i, j);
                }
            }
        }
    } else {
        /*
         * At poles compare only runs with the same opposite endpoint.
         */
        std::vector<std::pair<Index, Index>> edges;
        edges.reserve(size_t(size) * 2);
        for (Index i = 0; i < size; ++i) {
            edges.emplace_back(fan[i].from_, i);
            edges.emplace_back(fan[i].to_, i);
        }
        std::sort(edges.begin(), edges.end());
        for (size_t i = 0; i < edges.size(); ++i) {
            for (size_t j = i + 1; j < edges.size() && edges[i].first == edges[j].first; ++j) {
                join(edges[i].second, edges[j].second);
            }
        }
    }
    if (components == 1) {
        return 1;
    }

    /*
     * Group numbering depends only on source order, never on which root survived.
     */
    Index count = 0;
    for (Index i = 0; i < size; ++i) {
        auto& label = fan[Root(fan, i)].label_;
        if (label == UINT32_MAX) {
            label = count++;
        }
        labels[fan[i].id_] = label;
    }
    return count;
}

}

/**
 * @brief Interns positions without locks and restores deterministic first-use numbering.
 * @param points Original input points, unchanged during probing.
 * @return Number of distinct position groups.
 */
size_t CornerNormals::GroupPositions(std::span<const Vec> points) {
    const auto capacity = std::bit_ceil(2 * points.size());
    heads_.assign(capacity, UINT32_MAX);
    groups_.resize(points.size());
    std::atomic<bool> duplicates(false);

    /*
     * Only the slot index is shared. Positions predate the tasks and are read-only.
     * A collision always compares all three coordinates before reusing the group.
     */
    Base::ParallelFor(points.size(), 4096, [&](size_t i) {
        auto slot = PositionHash(points[i]) & (capacity - 1);
        for (;;) {
            std::atomic_ref<Index> entry(heads_[slot]);
            Index                  expected = UINT32_MAX;
            if (entry.compare_exchange_strong(
                    expected, static_cast<Index>(i), std::memory_order_relaxed)) {
                groups_[i] = static_cast<Index>(i);
                return;
            }
            if (points[expected] == points[i]) {
                groups_[i] = expected;
                duplicates.store(true, std::memory_order_relaxed);
                return;
            }
            slot = (slot + 1) & (capacity - 1);
        }
    });
    if (!duplicates.load(std::memory_order_relaxed)) {
        groups_.clear();
        return points.size();
    }

    /*
     * A representative can be any thread's point. Number representatives by the
     * first input vertex that references them, including across chunk boundaries.
     */
    std::fill_n(heads_.begin(), points.size(), UINT32_MAX);
    Index count = 0;
    for (auto& group : groups_) {
        auto& index = heads_[group];
        if (index == UINT32_MAX) {
            index = count++;
        }
        group = index;
    }
    return count;
}

/**
 * @brief Builds angle-weighted normals and optional crease duplicates.
 * @param points Original vertex positions.
 * @param indices Triangle corners, remapped only when splitting.
 * @param split Enable edge-connected angular clustering.
 * @param angle Maximum smooth angle in degrees.
 * @param output Positions after crease duplication, empty in smooth mode.
 * @param normals One unit normal per output vertex.
 * @param source Original vertex for each split output.
 */
void CornerNormals::Build(
    std::span<const Vec> points,
    std::vector<Index>&  indices,
    bool                 split,
    float                angle,
    std::vector<Vec>&    output,
    std::vector<Vec>&    normals,
    std::vector<Index>&  source) {
    const bool threaded = Base::Concurrency() > 1 && points.size() >= 4096;
    const bool coherent = threaded && ranges_.Build(indices, points.size()) && ranges_.IsParallel();
    if (!split) {
        /*
         * Compute expensive angles independently. Preserve the input addition
         * order at each point so serial and threaded results agree bit for bit.
         */
        normals.assign(points.size(), Vec(0));
        if (coherent) {
            ranges_.Visit<false>(indices, [&](size_t i, Index vertex) {
                normals[vertex] += directions_[i / 3] * Angle(points, indices, i);
            });
        } else if (indices.size() >= 8192 && Base::Concurrency() > 1) {
            weights_.resize(indices.size());
            Base::ParallelFor(
                indices.size(), 2048, [&](size_t i) { weights_[i] = Angle(points, indices, i); });
            for (size_t i = 0; i < indices.size(); ++i) {
                normals[indices[i]] += directions_[i / 3] * weights_[i];
            }
        } else {
            for (size_t i = 0; i < indices.size(); ++i) {
                normals[indices[i]] += directions_[i / 3] * Angle(points, indices, i);
            }
        }
        Base::ParallelFor(
            normals.size(), 2048, [&](size_t i) { normals[i] = Unit(normals[i], {0, 1, 0}); });
        return;
    }

    /*
     * Build singly linked fans backwards. Walking them forwards reproduces
     * the source triangle order without a histogram or sorting pass.
     */
    const size_t count = GroupPositions(points);
    const auto   group = [&](Index id) { return groups_.empty() ? id : groups_[id]; };
    heads_.assign(count, UINT32_MAX);
    next_.resize(indices.size());
    labels_.resize(indices.size());
    offsets_.resize(count + 1);
    const auto prepend = [&](size_t i, Index vertex) {
        auto& head = heads_[vertex];
        next_[i]   = head;
        head       = static_cast<Index>(i);
    };
    if (coherent && groups_.empty()) {
        ranges_.Visit<true>(indices, prepend);
    } else {
        for (size_t i = indices.size(); i-- > 0;) {
            prepend(i, group(indices[i]));
        }
    }
    const float cosine =
        std::cos(std::clamp(angle, 0.f, 180.f) * std::numbers::pi_v<float> / 180.f);
    Base::ParallelFor(count, 512, [&](size_t g) {
        /*
         * Reserve heap scratch only at high-valence poles. Common fans fit in
         * a few stack cache lines, including their connectivity and labels.
         */
        std::array<FanCorner, 16> local;
        std::vector<FanCorner>    large;
        Index                     size = 0;
        for (auto i = heads_[g]; i != UINT32_MAX; i = next_[i]) {
            const auto      x = group(indices[i % 3 == 2 ? i - 2 : i + 1]);
            const auto      y = group(indices[i % 3 == 0 ? i + 2 : i - 1]);
            const FanCorner item{i, x, y, size, UINT32_MAX};
            if (size < local.size()) {
                local[size] = item;
            } else {
                if (large.empty()) {
                    large.assign(local.begin(), local.end());
                }
                large.push_back(item);
            }
            ++size;
        }
        offsets_[g + 1] = Partition(
            large.empty() ? local.data() : large.data(), size, directions_, cosine, labels_.data());
    });

    /*
     * Every group now owns a disjoint output span. Keep original indices alive
     * until all neighbor angles have been read, then swap in the remapped stream.
     */
    offsets_[0] = 0;
    std::partial_sum(offsets_.begin(), offsets_.end(), offsets_.begin());
    const auto total = offsets_.back();
    output.resize(total);
    source.resize(total);
    normals.resize(total);
    Base::ParallelFor(count, 512, [&](size_t g) {
        const auto first = heads_[g];
        if (first == UINT32_MAX) {
            return;
        }
        const auto vertex = indices[first], begin = offsets_[g], end = offsets_[g + 1];
        for (auto id = begin; id < end; ++id) {
            output[id]  = points[vertex];
            source[id]  = vertex;
            normals[id] = Vec(0);
        }
        for (auto i = first; i != UINT32_MAX; i = next_[i]) {
            const auto id = end - begin == 1 ? begin : begin + labels_[i];
            labels_[i]    = id;
            normals[id] += directions_[i / 3] * Angle(points, indices, i);
        }
        for (auto id = begin; id < end; ++id) {
            normals[id] = Unit(normals[id], {0, 1, 0});
        }
    });
    indices.swap(labels_);
}

}
