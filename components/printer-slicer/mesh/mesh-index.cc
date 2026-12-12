/**
 * @file
 * @brief Welds mesh positions and indexes triangle Z intervals.
 */

#include "mesh-index.h"
#include "sample-ridges.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numeric>
#include <tuple>
#include <unordered_map>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Hashes exact double positions, including equivalent signed zeros.
 */
class PositionHash {
public:

    /**
     * @brief Combines the hashes of all coordinates.
     * @param point Finite XYZ position.
     * @return Hash suitable for exact position welding.
     */
    std::size_t operator()(const glm::dvec3& point) const noexcept {
        // Mix each axis independently so points on a plane remain well distributed.
        std::size_t hash = 0;
        for (const double axis : {point.x, point.y, point.z}) {
            hash ^= std::hash<double>{}(axis) + 0x9e3779b9u + (hash << 6) + (hash >> 2);
        }
        return hash;
    }
};

/**
 * @brief Builds the aggregate maximum Z of a sorted interval subtree.
 * @param mesh Mesh index under construction.
 * @param first First face in the subtree.
 * @param last One past the final face.
 * @param node Destination tree node.
 * @return Greatest end height of any contained face.
 */
double BuildIntervals(MeshIndex& mesh, std::size_t first, std::size_t last, std::size_t node) {
    // Small leaves amortize tree traversal over a short sequential scan.
    double maximum = 0.0;
    if (last - first <= 8) {
        for (; first < last; ++first) {
            maximum = std::max(maximum, mesh.faces_[first].high_);
        }
    } else {
        const auto middle = first + (last - first) / 2;
        maximum           = std::max(
            BuildIntervals(mesh, first, middle, node * 2),
            BuildIntervals(mesh, middle, last, node * 2 + 1));
    }
    mesh.maximum_z_[node] = maximum;
    return maximum;
}

}

/**
 * @brief Builds an exact welded mesh and a query index for slicing planes.
 * @param view Input vertices and triangle indices.
 * @param stop Cooperative cancellation.
 * @param mesh Validated output index.
 * @param contactPitch Spacing for independent mesh feature sampling, or zero to disable.
 * @param original Optional retained source mesh in input coordinates.
 * @return Structured error or NONE.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
SliceError IndexMesh(
    const MeshView& view,
    StopToken       stop,
    MeshIndex&      mesh,
    double          contactPitch,
    OriginalMesh*   original) {
    // Keep edge and position indices representable on all supported word sizes.
    constexpr auto   kInvalid           = std::numeric_limits<std::uint32_t>::max();
    constexpr double kMaximumCoordinate = 1e6;
    const bool       direct             = !view.faces_.empty();
    const auto       count              = direct ? view.faces_.size() : view.triangles_.size();
    if (direct && (!view.vertices_.empty() || !view.triangles_.empty())) {
        return {ErrorCode::INVALID_MESH, "Choose indexed geometry or positioned triangles."};
    }
    if ((!direct && view.vertices_.empty()) || count < 4) {
        return {ErrorCode::INVALID_MESH, "A closed mesh needs at least four triangles."};
    }
    if (view.vertices_.size() >= kInvalid || count >= kInvalid / 3u ||
        count > std::numeric_limits<std::size_t>::max() / 4u) {
        return {ErrorCode::RESOURCE_LIMIT, "Mesh exceeds the index capacity."};
    }

    // Canonicalize positions only when referenced; unused vertices do not move the bed.
    std::unordered_map<glm::dvec3, std::uint32_t, PositionHash> welded;
    std::vector<std::uint32_t>                remap(view.vertices_.size(), kInvalid);
    std::vector<std::array<std::uint32_t, 3>> triangles;
    triangles.reserve(count);
    // A connected closed triangular shell typically has F/2 + 2 distinct vertices.
    const auto expectedVertices =
        direct ? count / 2 + 2 : std::min(view.vertices_.size(), count / 2 + 2);
    welded.reserve(expectedVertices);
    mesh.vertices_.reserve(expectedVertices);
    glm::dvec3 low(kMaximumCoordinate);
    glm::dvec3 high(-kMaximumCoordinate);
    for (std::size_t i = 0; i < count; ++i) {
        if ((i & 1023u) == 0 && stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while welding the mesh.", i};
        }
        auto& indices = triangles.emplace_back();
        for (std::size_t corner = 0; corner < 3; ++corner) {
            const auto index = direct ? 0 : view.triangles_[i][corner];
            if (!direct && index >= view.vertices_.size()) {
                return {ErrorCode::INVALID_MESH, "Triangle index is out of range.", i};
            }
            if (!direct && remap[index] != kInvalid) {
                indices[corner] = remap[index];
                continue;
            }
            const auto position = direct ? view.faces_[i].vertices_[corner] : view.vertices_[index];
            for (const double axis : {position.x, position.y, position.z}) {
                if (!std::isfinite(axis) || std::abs(axis) > kMaximumCoordinate) {
                    return {ErrorCode::INVALID_MESH, "Unsupported vertex coordinate.", i};
                }
            }
            const auto [entry, inserted] =
                welded.try_emplace(position, static_cast<std::uint32_t>(mesh.vertices_.size()));
            if (inserted) {
                mesh.vertices_.push_back(position);
                low  = glm::min(low, position);
                high = glm::max(high, position);
            }
            indices[corner] = entry->second;
            if (!direct) {
                remap[index] = entry->second;
            }
        }
    }

    // Local coordinates preserve precision during planar booleans and scan conversion.
    mesh.origin_ = low;
    mesh.size_   = high - low;
    if (glm::any(glm::lessThanEqual(mesh.size_, glm::dvec3(0.0)))) {
        return {ErrorCode::INVALID_MESH, "The mesh has zero extent on an axis."};
    }
    if (original) {
        original->vertices_ = mesh.vertices_;
        original->bed_z_    = low.z;
    }
    mesh.levels_.reserve(mesh.vertices_.size());
    for (auto& position : mesh.vertices_) {
        position -= low;
        mesh.levels_.push_back(position.z);
    }
    std::sort(mesh.levels_.begin(), mesh.levels_.end());
    mesh.levels_.erase(std::unique(mesh.levels_.begin(), mesh.levels_.end()), mesh.levels_.end());
    welded.clear();

    // Store the first triangle and incidence bit alongside each shared edge ID.
    std::unordered_map<std::uint64_t, std::uint32_t> edgeIndices;
    std::vector<std::size_t>                         firstUse;
    std::vector<std::uint32_t>                       parents(count);
    // Every edge on a closed triangular manifold has two incident faces.
    const auto expectedEdges = count + count / 2;
    edgeIndices.reserve(expectedEdges);
    firstUse.reserve(expectedEdges);
    mesh.edges_.reserve(expectedEdges);
    std::iota(parents.begin(), parents.end(), 0u);
    const auto root = [&](std::uint32_t i) {
        while (parents[i] != i) {
            parents[i] = parents[parents[i]];
            i          = parents[i];
        }
        return i;
    };
    std::vector<bool> minimum(contactPitch > 0.0 ? mesh.vertices_.size() : 0, true);
    std::vector<std::array<std::uint32_t, 2>> ridges;
    mesh.faces_.reserve(triangles.size());
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        if ((i & 1023u) == 0 && stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while checking mesh edges.", i};
        }
        const auto& triangle = triangles[i];
        const auto& a        = mesh.vertices_[triangle[0]];
        const auto& b        = mesh.vertices_[triangle[1]];
        const auto& c        = mesh.vertices_[triangle[2]];
        const auto  normal   = glm::cross(b - a, c - a);
        const auto  length   = glm::length(normal);
        if (!(length > 0.0)) {
            return {ErrorCode::INVALID_MESH, "Triangle has zero area.", i};
        }

        IndexedFace face{
            {}, std::min({a.z, b.z, c.z}), std::max({a.z, b.z, c.z}), std::abs(normal.z) / length};
        face.shell_ = static_cast<std::uint32_t>(i);
        for (std::size_t j = 0; j < 3; ++j) {
            const auto [start, end] = std::minmax(triangle[j], triangle[(j + 1) % 3]);
            const auto key          = (static_cast<std::uint64_t>(start) << 32) | end;
            const auto [entry, inserted] =
                edgeIndices.try_emplace(key, static_cast<std::uint32_t>(mesh.edges_.size()));
            const auto edge = entry->second;
            if (inserted) {
                const double z0 = mesh.vertices_[start].z, z1 = mesh.vertices_[end].z;
                if (contactPitch > 0.0 && z0 >= z1) {
                    minimum[start] = false;
                }
                if (contactPitch > 0.0 && z1 >= z0) {
                    minimum[end] = false;
                }
                mesh.edges_.push_back({start, end});
                firstUse.push_back(i);
            } else if (firstUse[edge] == triangles.size()) {
                return {ErrorCode::NON_MANIFOLD_MESH, "Edge has more than two incident faces.", i};
            } else {
                const double z = mesh.vertices_[start].z;
                if (contactPitch > 0.0 && z > 0.0 && z == mesh.vertices_[end].z &&
                    mesh.vertices_[triangle[(j + 2) % 3]].z > z) {
                    const auto& other = triangles[firstUse[edge]];
                    if (std::any_of(other.begin(), other.end(), [&](auto vertex) {
                            return mesh.vertices_[vertex].z > z;
                        })) {
                        ridges.push_back({start, end});
                    }
                }
                parents[root(face.shell_)] = root(static_cast<std::uint32_t>(firstUse[edge]));
                firstUse[edge]             = triangles.size();
            }
            face.edges_[j] = edge;
        }
        if (face.low_ != face.high_) {
            mesh.faces_.push_back(face);
        }
    }
    for (const auto first : firstUse) {
        if (first != triangles.size()) {
            return {ErrorCode::OPEN_MESH, "Edge has only one incident face.", first};
        }
    }

    for (auto& face : mesh.faces_) {
        face.shell_ = root(face.shell_);
    }
    for (std::size_t i = 0; i < minimum.size(); ++i) {
        if (minimum[i] && mesh.vertices_[i].z > 0.0) {
            mesh.tips_.push_back(mesh.vertices_[i]);
        }
    }
    if (!ridges.empty()) {
        const auto status = SampleRidges(ridges, mesh.vertices_, contactPitch, stop, mesh.tips_);
        if (status.code_ != ErrorCode::NONE) {
            return status;
        }
    }
    std::ranges::sort(
        mesh.tips_, {}, [](glm::dvec3 point) { return std::array{point.z, point.y, point.x}; });

    // Canonical face order and bounded leaves keep queries independent of worker order.
    std::sort(mesh.faces_.begin(), mesh.faces_.end(), [](const auto& a, const auto& b) {
        return std::tie(a.low_, a.high_, a.edges_) < std::tie(b.low_, b.high_, b.edges_);
    });
    mesh.maximum_z_.resize(mesh.faces_.size() + 2);
    BuildIntervals(mesh, 0, mesh.faces_.size(), 1);
    if (original) {
        original->triangles_ = std::move(triangles);
    }
    return {};
}
}
