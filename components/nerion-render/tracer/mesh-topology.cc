/**
 * @file mesh-topology.cc
 * @brief Keep authored mesh connectivity distinct from welded curvature neighborhoods.
 */

#include "mesh-topology.h"
#include "../scene/geometry.h"
#include "../svm/geometry-fields.h"
#include "../svm/nodes/lattice.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <numeric>
#include <stdexcept>
#include <vector>

namespace XOS::Nerion::Detail {
namespace {

using Index = std::uint32_t;
using Edge  = std::array<Index, 2>;

/**
 * @brief Read one object-space vector from a vertex stream.
 * @param input Source components.
 * @return Vector in the authored basis.
 */
glm::vec3 Vector(Vec3 input) noexcept {
    return {input.x_, input.y_, input.z_};
}

/**
 * @brief Normalize a direction while preserving coincident endpoints.
 * @param value Edge or normal sum.
 * @return Unit direction or zero for a degenerate vector.
 */
glm::vec3 Unit(glm::vec3 value) noexcept {
    const float squared = glm::dot(value, value);
    return squared > 0.f ? value / std::sqrt(squared) : glm::vec3{};
}

/**
 * @brief Join endpoints of original edges in deterministic mesh construction order.
 * @param corners Index stream in triangle order.
 * @param values Vertex attribute pairs receiving the component hash in Y.
 * @param stop Cancellation token for large meshes.
 */
void AssignIslands(
    std::span<const Index> corners,
    std::span<glm::vec2>   values,
    TraceStopToken         stop) {
    std::vector<Index> parent(values.size());
    std::iota(parent.begin(), parent.end(), 0u);
    std::vector<std::uint8_t> rank(values.size());
    const auto                root = [&](Index vertex) {
        while (parent[vertex] != vertex) {
            parent[vertex] = parent[parent[vertex]];
            vertex         = parent[vertex];
        }
        return vertex;
    };
    /*
     * Match the reference mesh builder's ordered edge buckets. Repeated
     * edges cannot change the forest after the first successful union.
     * In particular, merging coincident vertices here would join seams.
     */
    const unsigned buckets = corners.size() < 3000 ? 1u : 8u;
    for (unsigned group = 0; group < buckets; ++group) {
        for (std::size_t i = 0; i + 2 < corners.size(); i += 3) {
            if ((i & 4095u) < 3 && stop.stop_requested()) {
                return;
            }
            Index previous = corners[i + 2];
            for (unsigned j = 0; j < 3; ++j) {
                const auto current = corners[i + j];
                auto       a       = std::min(previous, current);
                auto       b       = std::max(previous, current);
                previous           = current;
                if (a % buckets != group) {
                    continue;
                }
                a = root(a);
                b = root(b);
                if (a == b) {
                    continue;
                }
                if (rank[a] < rank[b]) {
                    std::swap(a, b);
                }
                parent[b] = a;
                rank[a] += rank[a] == rank[b];
            }
        }
    }
    for (Index i = 0; i < values.size(); ++i) {
        values[i].y = float(Lattice<1>({root(i)})) * (1.f / 4294967295.f);
    }
}

/**
 * @brief Find coincident position groups for curvature, without touching authored mesh indices.
 * @param positions Object-space vertex positions.
 * @param stop Cancellation token.
 * @return Representative index per input, or an empty vector after cancellation.
 */
std::vector<Index> Weld(std::span<const glm::vec3> positions, TraceStopToken stop) {
    std::vector<Index> order(positions.size()), representative(positions.size());
    std::iota(order.begin(), order.end(), 0u);
    const auto projection = [&](Index i) {
        const auto p = positions[i];
        return p.x + p.y + p.z;
    };
    /*
     * A total order keeps split UV vertices adjacent. Sorting equal sums
     * by position also bounds the scan on diagonal grids.
     */
    std::ranges::sort(order, [&](Index a, Index b) {
        if (projection(a) != projection(b)) {
            return projection(a) < projection(b);
        }
        const auto p = positions[a], q = positions[b];
        if (p.x != q.x) {
            return p.x < q.x;
        }
        if (p.y != q.y) {
            return p.y < q.y;
        }
        if (p.z != q.z) {
            return p.z < q.z;
        }
        return a > b;
    });
    constexpr float epsilon = std::numeric_limits<float>::epsilon();
    /*
     * Walk backwards so a duplicate can reuse an already resolved root.
     */
    for (std::size_t i = order.size(); i-- > 0;) {
        if ((i & 4095u) == 0 && stop.stop_requested()) {
            return {};
        }
        const auto a      = order[i];
        representative[a] = a;
        auto next         = order.begin() + i + 1;
        while (next != order.end()) {
            const auto b = *next++;
            if (projection(b) - projection(a) > 3.f * epsilon) {
                break;
            }
            const auto d = positions[b] - positions[a];
            if (glm::dot(d, d) < epsilon) {
                representative[a] = representative[b];
                break;
            }
            /*
             * A planar mesh can have millions of distinct points with
             * the same projection. Skip the rest of a sorted run as soon
             * as one coordinate alone excludes every remaining candidate.
             */
            if (projection(a) == projection(b) && next != order.end()) {
                if (d.x * d.x >= epsilon) {
                    next = std::partition_point(
                        next, order.end(), [&](Index k) { return projection(k) == projection(a); });
                } else if (d.x == 0.f && d.y * d.y >= epsilon) {
                    next = std::partition_point(next, order.end(), [&](Index k) {
                        return projection(k) == projection(a) && positions[k].x == positions[a].x;
                    });
                }
            }
        }
    }
    return representative;
}

/**
 * @brief Evaluate signed curvature from the average edge direction and smooth it by one ring.
 * @param vertices Object-space positions and optional authored shading normals.
 * @param corners Vertex references in triangle order.
 * @param values Per-vertex results receiving pointiness in X.
 * @param stop Cancellation token.
 */
void AssignPointiness(
    std::span<const Vertex> vertices,
    std::span<const Index>  corners,
    std::span<glm::vec2>    values,
    TraceStopToken          stop) {
    const auto             count = vertices.size();
    std::vector<glm::vec3> positions(count), normals(count), sums(count);
    bool                   missing = false;
    for (Index i = 0; i < count; ++i) {
        positions[i] = Vector(vertices[i].position_);
        normals[i]   = Unit(Vector(vertices[i].normal_));
        missing |= normals[i] == glm::vec3{};
    }
    const auto roots = Weld(positions, stop);
    if (roots.empty()) {
        return;
    }
    std::vector<Edge> edges;
    edges.reserve(corners.size());
    for (std::size_t i = 0; i + 2 < corners.size(); i += 3) {
        if ((i & 4095u) < 3 && stop.stop_requested()) {
            return;
        }
        const auto triangle = corners.subspan(i, 3);
        const auto a        = positions[triangle[0]];
        const auto face =
            missing ? Unit(glm::cross(positions[triangle[1]] - a, positions[triangle[2]] - a))
                    : glm::vec3{};
        for (unsigned j = 0; j < 3; ++j) {
            const Index p = triangle[j], q = triangle[(j + 1) % 3];
            const auto  first = roots[p], second = roots[q];
            edges.push_back({std::min(first, second), std::max(first, second)});
            /*
             * For meshes without a custom normal stream, accumulate
             * corner-angle weighted normals before welding seam vertices.
             */
            if (missing && normals[p] == glm::vec3{}) {
                const auto e = Unit(positions[q] - positions[p]);
                const auto f = Unit(positions[triangle[(j + 2) % 3]] - positions[p]);
                sums[p] += face * std::acos(std::clamp(glm::dot(e, f), -1.f, 1.f));
            }
        }
    }
    for (Index i = 0; i < count; ++i) {
        if (normals[i] == glm::vec3{}) {
            normals[i] = Unit(sums[i]);
        }
        sums[i] = {};
    }
    for (Index i = 0; i < count; ++i) {
        sums[roots[i]] += normals[i];
    }
    /*
     * Deduplicate welded edges once for both the curvature and blur passes.
     */
    std::ranges::sort(edges);
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    std::ranges::fill(normals, glm::vec3{});
    std::vector<unsigned> degree(count);
    for (const auto& [a, b] : edges) {
        const auto axis = Unit(positions[b] - positions[a]);
        normals[a] += axis;
        normals[b] -= axis;
        ++degree[a];
        ++degree[b];
    }
    std::vector<float> raw(count);
    for (Index i = 0; i < count; ++i) {
        if (degree[i]) {
            const auto cosine = glm::dot(Unit(sums[i]), normals[i] / float(degree[i]));
            raw[i] = std::acos(std::clamp(cosine, -1.f, 1.f)) / std::numbers::pi_v<float>;
        }
        values[i].x = raw[i];
    }
    for (const auto& [a, b] : edges) {
        values[a].x += raw[b];
        values[b].x += raw[a];
    }
    for (Index i = 0; i < count; ++i) {
        values[i].x /= float(degree[i] + 1);
    }
    for (Index i = 0; i < count; ++i) {
        values[i].x = values[roots[i]].x;
    }
}

}  // namespace

/**
 * @brief Compute requested curvature and connected-component attributes in object space.
 * @param geometry Local mesh after applying morph targets.
 * @param fields Live selector bits from the SVM program.
 * @param result One pair of pointiness and island value per mesh vertex.
 * @param stop Cancellation token for large surface scans.
 * @throws std::invalid_argument If the output does not match the triangle mesh.
 */
void MeshTopology::Resolve(
    const Geometry&      geometry,
    unsigned             fields,
    std::span<glm::vec2> result,
    TraceStopToken       stop) {
    const auto vertices = geometry.Vertices();
    if (result.size() != vertices.size() || geometry.Topology() != PrimitiveTopology::TRIANGLES) {
        throw std::invalid_argument("Mesh attribute count does not match the triangle mesh");
    }
    fields &= kPointinessField | kIslandField;
    if (!fields || vertices.empty() || stop.stop_requested()) {
        return;
    }
    auto& streams = *geometry.attributes_;
    std::call_once(
        streams.topology_once_, [&] { streams.topology_ = std::make_shared<MeshTopology>(); });
    auto&                 cache = *streams.topology_;
    const std::lock_guard lock(cache.mutex_);
    if (stop.stop_requested()) {
        return;
    }
    /*
     * The packed frame must be independent of what an earlier graph read.
     * Unused lanes stay zero even if another job has already requested them.
     */
    const auto copy = [&] {
        if (fields == (kIslandField | kPointinessField)) {
            std::ranges::copy(cache.values_, result.begin());
        } else {
            const unsigned lane = fields == kIslandField ? 1 : 0;
            for (std::size_t i = 0; i < result.size(); ++i) {
                result[i]       = {};
                result[i][lane] = cache.values_[i][lane];
            }
        }
    };
    const auto pending = fields & ~cache.ready_;
    if (!pending) {
        copy();
        return;
    }
    cache.values_.resize(vertices.size(), glm::vec2{});
    auto               corners = geometry.Indices();
    std::vector<Index> linear;
    if (corners.empty()) {
        linear.resize(vertices.size());
        std::iota(linear.begin(), linear.end(), 0u);
        corners = linear;
    }
    if (pending & kIslandField) {
        AssignIslands(corners, cache.values_, stop);
        if (stop.stop_requested()) {
            return;
        }
        cache.ready_ |= kIslandField;
    }
    if (pending & kPointinessField) {
        AssignPointiness(vertices, corners, cache.values_, stop);
        if (stop.stop_requested()) {
            return;
        }
        cache.ready_ |= kPointinessField;
    }
    copy();
}

}  // namespace XOS::Nerion::Detail
