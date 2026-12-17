/**
 * @file mesh-3d-creased-normals.cc
 * @brief Mesh 3d creased normals for geometry primitives.
 */

#include "mesh-3d-creased-normals.h"

#include "mesh-3d.h"
#include "base/parallel/parallel.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <utility>

#include <glm/geometric.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Math {

namespace {

/**
 * @brief Normal epsilon squared.
 */
constexpr float kNormalEpsilonSquared = 1.0e-24f;

/**
 * @brief Dot epsilon.
 */
constexpr float kDotEpsilon = 1.0e-6f;

/**
 * @brief Minimum element count before work is split between worker threads.
 */
constexpr std::size_t kParallelThreshold = 1024;

static_assert(sizeof(glm::vec3) == 3 * sizeof(float));

/**
 * @brief Computes the canonical bits result for geometry.
 * @param value Value to store or compare.
 * @return Canonical bits.
 */
uint32_t CanonicalBits(float value) noexcept {
    const uint32_t bits = std::bit_cast<uint32_t>(value);
    return (bits & 0x7fffffffu) == 0u ? 0u : bits;
}

/**
 * @brief Computes the hash bits result for geometry.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @return Hash bits.
 */
uint32_t HashBits(uint32_t x, uint32_t y, uint32_t z) noexcept {
    uint32_t hash = (x ^ 0x9e3779b9u) * 0x85ebca6bu;
    hash          = (hash ^ y) * 0xc2b2ae35u;
    return ((hash ^ z) * 0x27d4eb2fu) ^ (hash >> 15u);
}

/**
 * @brief Reads the vector.
 * @param values Values.
 * @param index Zero-based element index.
 * @return Vector.
 */
glm::vec3 ReadVector(const std::vector<float>* values, std::size_t index) noexcept {
    const std::size_t offset = index * 3;
    return {(*values)[offset], (*values)[offset + 1], (*values)[offset + 2]};
}

/**
 * @brief Writes the vector.
 * @param values Values.
 * @param index Zero-based element index.
 * @param value Value to store or compare.
 */
void WriteVector(std::vector<float>* values, std::size_t index, const glm::vec3& value) noexcept {
    const std::size_t offset = index * 3;
    (*values)[offset]        = value.x;
    (*values)[offset + 1]    = value.y;
    (*values)[offset + 2]    = value.z;
}

/**
 * @brief Performs the for each index step for geometry.
 * @param count Number of entries to process.
 * @param function Function.
 */
template <typename Function>
void ForEachIndex(std::size_t count, Function&& function) {
    Base::ParallelFor(count, kParallelThreshold, std::forward<Function>(function));
}

}

/**
 * @brief Initializes the mesh3D creased normals with its default state.
 */
Mesh3DCreasedNormals::Mesh3DCreasedNormals() {
}

/**
 * @brief Builds the mesh3D creased normals from the current inputs.
 * @param vertices Vertex data in traversal order.
 * @param indices Ordered index buffer.
 * @param creaseAngleRadians Crease angle radians.
 * @param indexed Flag controlling indexed.
 * @param opacities Opacities.
 * @param paints Paints.
 * @param cornerNormals Corner normals.
 * @throws std::invalid_argument CreaseAngleRadians must be in [0, pi].
 */
void Mesh3DCreasedNormals::Build(
    std::span<const float>    vertices,
    std::span<const uint32_t> indices,
    float                     creaseAngleRadians,
    bool                      indexed,
    std::span<const float>    opacities,
    std::span<const float>    paints,
    std::span<const float>    cornerNormals) {
    vertices_.clear();
    indices_.clear();
    normals_.clear();
    opacities_.clear();
    paints_.clear();
    corner_groups_.clear();
    group_offsets_.clear();
    grouped_corners_.clear();
    face_normals_.clear();
    face_areas_.clear();
    group_count_ = 0;

    if (!std::isfinite(creaseAngleRadians) || creaseAngleRadians < 0.0f ||
        creaseAngleRadians > std::numbers::pi_v<float>) {
        throw std::invalid_argument("creaseAngleRadians must be in [0, pi]");
    }
    crease_dot_ = std::cos(creaseAngleRadians);
    ValidateInput(vertices, indices);
    if (!opacities.empty()) {
        if (opacities.size() != vertices.size() / 3) {
            throw std::invalid_argument("opacity must contain one scalar per source vertex");
        }

        for (float value : opacities) {
            if (!std::isfinite(value) || value < 0.0f || value > 1.0f) {
                throw std::invalid_argument("opacity values must be finite and in [0,1]");
            }
        }
    }
    if (!paints.empty()) {
        if (paints.size() != vertices.size() / 3U * 4U) {
            throw std::invalid_argument("paint must contain RGBA per source vertex");
        }

        for (std::size_t vertex = 0U; vertex < paints.size() / 4U; ++vertex) {
            const float alpha = paints[vertex * 4U + 3U];
            if (!std::isfinite(alpha) || alpha < 0.0f || alpha > 1.0f) {
                throw std::invalid_argument("paint alpha must be finite and in [0,1]");
            }

            for (unsigned channel = 0U; channel < 3U; ++channel) {
                const float value = paints[vertex * 4U + channel];
                if (!std::isfinite(value) || value < 0.0f || value > alpha) {
                    throw std::invalid_argument("paint RGB must be finite and in [0,alpha]");
                }
            }
        }
    }
    ExpandTriangles(vertices, indices, cornerNormals.empty());
    if (!opacities.empty()) {
        opacities_.resize(indices.size());
        for (std::size_t corner = 0; corner < indices.size(); ++corner) {
            opacities_[corner] = opacities[indices[corner]];
        }
    }
    if (!paints.empty()) {
        paints_.resize(indices.size() * 4U);
        for (std::size_t corner = 0U; corner < indices.size(); ++corner) {
            std::copy_n(paints.data() + indices[corner] * 4U, 4U, paints_.data() + corner * 4U);
        }
    }
    if (cornerNormals.empty() || indexed) {
        BuildPositionGroups(indices, vertices.size() / 3);
    }
    if (cornerNormals.empty()) {
        BuildCornerNormals(indexed);
    } else {
        if (cornerNormals.size() != vertices_.size()) {
            throw std::invalid_argument("corner normal count must match triangle corners");
        }

        for (std::size_t corner = 0; corner < cornerNormals.size(); corner += 3U) {
            const glm::dvec3 normal(
                cornerNormals[corner], cornerNormals[corner + 1U], cornerNormals[corner + 2U]);
            const double squared = glm::dot(normal, normal);
            if (!std::isfinite(squared) || std::abs(squared - 1.0) > 0.001) {
                throw std::invalid_argument("corner normals must be finite unit directions");
            }
        }
        normals_.assign(cornerNormals.begin(), cornerNormals.end());
        if (indexed) {
            const auto compare = [this](uint32_t left, uint32_t right) {
                int order = std::memcmp(
                    normals_.data() + left * 3U, normals_.data() + right * 3U, 3U * sizeof(float));
                if (order != 0) {
                    return order;
                }
                order = std::memcmp(
                    vertices_.data() + left * 3U,
                    vertices_.data() + right * 3U,
                    3U * sizeof(float));
                if (order != 0) {
                    return order;
                }
                if (!opacities_.empty() && opacities_[left] != opacities_[right]) {
                    return opacities_[left] < opacities_[right] ? -1 : 1;
                }
                if (!paints_.empty()) {
                    for (std::size_t channel = 0; channel < 4U; ++channel) {
                        const float a = paints_[left * 4U + channel];
                        const float b = paints_[right * 4U + channel];
                        if (a != b) {
                            return a < b ? -1 : 1;
                        }
                    }
                }

                return 0;
            };
            for (std::size_t group = 0; group < group_count_; ++group) {
                const std::size_t begin = group_offsets_[group], end = group_offsets_[group + 1];
                if (end - begin > 32U) {
                    const uint32_t first = grouped_corners_[begin];
                    if (std::all_of(
                            grouped_corners_.begin() + begin + 1,
                            grouped_corners_.begin() + end,
                            [&compare, first](uint32_t corner) {
                                return compare(corner, first) == 0;
                            })) {
                        for (std::size_t at = begin + 1; at < end; ++at) {
                            indices_[grouped_corners_[at]] = first;
                        }
                        continue;
                    }

                    /*
                     * Reuse the corner workspace; high-valence fans must not scan every pair.
                     */
                    std::sort(
                        grouped_corners_.begin() + begin,
                        grouped_corners_.begin() + end,
                        [&compare](uint32_t left, uint32_t right) {
                            const int order = compare(left, right);
                            return order == 0 ? left < right : order < 0;
                        });
                    uint32_t seed = grouped_corners_[begin];
                    for (std::size_t at = begin + 1; at < end; ++at) {
                        const uint32_t corner = grouped_corners_[at];
                        if (compare(corner, seed) == 0) {
                            indices_[corner] = seed;
                        } else {
                            seed = corner;
                        }
                    }
                } else {
                    for (std::size_t at = begin; at < end; ++at) {
                        const uint32_t corner = grouped_corners_[at];
                        for (std::size_t previous = begin; previous < at; ++previous) {
                            const uint32_t seed = grouped_corners_[previous];
                            if (compare(corner, seed) == 0) {
                                indices_[corner] = indices_[seed];
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
    if (indexed) {
        std::size_t vertexCount = 0;
        for (std::size_t corner = 0; corner < indices_.size(); ++corner) {
            const uint32_t representative = indices_[corner];
            if (representative == corner) {
                for (std::size_t axis = 0; axis < 3; ++axis) {
                    vertices_[vertexCount * 3 + axis] = vertices_[corner * 3 + axis];
                    normals_[vertexCount * 3 + axis]  = normals_[corner * 3 + axis];
                }
                if (!opacities_.empty()) {
                    opacities_[vertexCount] = opacities_[corner];
                }
                if (!paints_.empty()) {
                    std::copy_n(
                        paints_.data() + corner * 4U, 4U, paints_.data() + vertexCount * 4U);
                }
                indices_[corner] = static_cast<uint32_t>(vertexCount++);
            } else {
                indices_[corner] = indices_[representative];
            }
        }
        vertices_.resize(vertexCount * 3);
        normals_.resize(vertices_.size());
        if (!opacities_.empty()) {
            opacities_.resize(vertexCount);
        }
        if (!paints_.empty()) {
            paints_.resize(vertexCount * 4U);
        }
    }
}

/**
 * @brief Builds the mesh3D creased normals from the current inputs.
 * @param mesh Surface mesh borrowed for the operation.
 * @param creaseAngleRadians Crease angle radians.
 * @param indexed Flag controlling indexed.
 * @throws std::invalid_argument Mesh must not be nullptr.
 */
void Mesh3DCreasedNormals::Build(const Mesh3D* mesh, float creaseAngleRadians, bool indexed) {
    if (mesh == nullptr) {
        Build(std::span<const float>{}, std::span<const uint32_t>{}, creaseAngleRadians);
        throw std::invalid_argument("mesh must not be nullptr");
    }
    const std::span<const float> vertices =
        mesh->vertices_.empty()
            ? std::span<const float>{}
            : std::span<const float>{
                  glm::value_ptr(mesh->vertices_.front()), mesh->vertices_.size() * 3};
    const std::span<const float> normals =
        mesh->corner_normals_.empty()
            ? std::span<const float>{}
            : std::span<const float>(
                  &mesh->corner_normals_.front().x, mesh->corner_normals_.size() * 3U);
    Build(
        vertices,
        mesh->indices_,
        creaseAngleRadians,
        indexed,
        mesh->opacities_,
        mesh->paints_,
        creaseAngleRadians == default_crease_angle_ ? normals : std::span<const float>{});
}

/**
 * @brief Retrieves the vertices.
 * @return Borrowed pointer to the vertices, valid while its owner retains the storage.
 */
const std::vector<float>* Mesh3DCreasedNormals::GetVertices() const noexcept {
    return &vertices_;
}

/**
 * @brief Retrieves the indices.
 * @return Borrowed pointer to the indices, valid while its owner retains the storage.
 */
const std::vector<uint32_t>* Mesh3DCreasedNormals::GetIndices() const noexcept {
    return &indices_;
}

/**
 * @brief Retrieves the normals.
 * @return Borrowed pointer to the normals, valid while its owner retains the storage.
 */
const std::vector<float>* Mesh3DCreasedNormals::GetNormals() const noexcept {
    return &normals_;
}

/**
 * @brief Retrieves the opacities.
 * @return Borrowed pointer to the opacities, valid while its owner retains the storage.
 */
const std::vector<float>* Mesh3DCreasedNormals::GetOpacities() const noexcept {
    return &opacities_;
}

/**
 * @brief Retrieves the paints.
 * @return Borrowed pointer to the paints, valid while its owner retains the storage.
 */
const std::vector<float>* Mesh3DCreasedNormals::GetPaints() const noexcept {
    return &paints_;
}

/**
 * @brief Validates the input.
 * @param vertices Vertex data in traversal order.
 * @param indices Ordered index buffer.
 * @throws std::invalid_argument Vertices must contain three floats per vertex.
 * @throws std::out_of_range Triangle index is outside vertices.
 * @throws std::overflow_error Non-indexed mesh exceeds uint32_t indexing capacity.
 */
void Mesh3DCreasedNormals::ValidateInput(
    std::span<const float>    vertices,
    std::span<const uint32_t> indices) const {
    if (vertices.size() % 3 != 0) {
        throw std::invalid_argument("vertices must contain three floats per vertex");
    }
    if (indices.size() % 3 != 0) {
        throw std::invalid_argument("indices must contain three indices per triangle");
    }
    const std::size_t vertexCount = vertices.size() / 3;
    for (const uint32_t index : indices) {
        if (index >= vertexCount) {
            throw std::out_of_range("triangle index is outside vertices");
        }
    }
    if (indices.size() > std::numeric_limits<uint32_t>::max()) {
        throw std::overflow_error("non-indexed mesh exceeds uint32_t indexing capacity");
    }
}

/**
 * @brief Expands the triangles.
 * @param vertices Vertex data in traversal order.
 * @param indices Ordered index buffer.
 * @param calculateNormals Flag controlling calculate normals.
 */
void Mesh3DCreasedNormals::ExpandTriangles(
    std::span<const float>    vertices,
    std::span<const uint32_t> indices,
    bool                      calculateNormals) {
    vertices_.resize(indices.size() * 3);
    indices_.resize(indices.size());

    const std::size_t faceCount = indices.size() / 3;
    if (calculateNormals) {
        face_normals_.resize(faceCount * 3);
        face_areas_.resize(faceCount);
    }

    ForEachIndex(faceCount, [&](std::size_t face) {
        for (std::size_t corner = face * 3; corner < face * 3 + 3; ++corner) {
            const std::size_t source = static_cast<std::size_t>(indices[corner]) * 3;
            const std::size_t target = corner * 3;
            vertices_[target]        = vertices[source];
            vertices_[target + 1]    = vertices[source + 1];
            vertices_[target + 2]    = vertices[source + 2];
            indices_[corner]         = static_cast<uint32_t>(corner);
        }

        /*
         * Analytic corner normals already describe the surface; no face geometry is needed.
         */
        if (!calculateNormals) {
            return;
        }
        const glm::dvec3 a      = ReadVector(&vertices_, face * 3);
        const glm::dvec3 b      = ReadVector(&vertices_, face * 3 + 1);
        const glm::dvec3 c      = ReadVector(&vertices_, face * 3 + 2);
        const glm::dvec3 normal = glm::cross(b - a, c - a);
        const double     area   = glm::length(normal);

        /*
         * A nonzero face remains valid at any model scale; only exact degeneracy is skipped.
         */
        WriteVector(&face_normals_, face, area > 0.0 ? glm::vec3(normal / area) : glm::vec3(0));
        face_areas_[face] = area;
    });
}

/**
 * @brief Builds the position groups.
 * @param sourceIndices Source indices.
 * @param sourceVertexCount Source vertex count.
 */
void Mesh3DCreasedNormals::BuildPositionGroups(
    std::span<const uint32_t> sourceIndices,
    std::size_t               sourceVertexCount) {
    const std::size_t cornerCount = indices_.size();
    corner_groups_.assign(cornerCount, 0u);
    group_count_ = 0;
    if (cornerCount == 0) {
        group_offsets_.assign(1, 0u);
        grouped_corners_.clear();
        return;
    }

    std::size_t capacity = 8;
    while (capacity < std::min(cornerCount, sourceVertexCount) * 2) {
        capacity *= 2;
    }
    const std::size_t mask = capacity - 1;

    /*
     * Unassigned.
     */
    constexpr uint32_t    kUnassigned = std::numeric_limits<uint32_t>::max();
    std::vector<uint32_t> slots(capacity, kUnassigned);

    /*
     * Keep the corner-order grouping, and avoid a large map for sparse input spans.
     */
    std::vector<uint32_t> sourceGroups(
        sourceVertexCount < cornerCount ? sourceVertexCount : 0, kUnassigned);

    for (std::size_t corner = 0; corner < cornerCount; ++corner) {
        const uint32_t source = sourceIndices[corner];
        if (!sourceGroups.empty() && sourceGroups[source] != kUnassigned) {
            corner_groups_[corner] = sourceGroups[source];
            continue;
        }
        const std::size_t offset = corner * 3;
        const uint32_t    x      = CanonicalBits(vertices_[offset]);
        const uint32_t    y      = CanonicalBits(vertices_[offset + 1]);
        const uint32_t    z      = CanonicalBits(vertices_[offset + 2]);
        std::size_t       slot   = HashBits(x, y, z) & mask;

        for (;;) {
            const uint32_t representative = slots[slot];
            if (representative == kUnassigned) {
                slots[slot]            = static_cast<uint32_t>(corner);
                corner_groups_[corner] = static_cast<uint32_t>(group_count_++);
                break;
            }
            const std::size_t representativeOffset = static_cast<std::size_t>(representative) * 3;
            if (CanonicalBits(vertices_[representativeOffset]) == x &&
                CanonicalBits(vertices_[representativeOffset + 1]) == y &&
                CanonicalBits(vertices_[representativeOffset + 2]) == z) {
                corner_groups_[corner] = corner_groups_[representative];
                break;
            }
            slot = (slot + 1) & mask;
        }
        if (!sourceGroups.empty()) {
            sourceGroups[source] = corner_groups_[corner];
        }
    }

    group_offsets_.assign(group_count_ + 1, 0u);
    for (const uint32_t group : corner_groups_) {
        ++group_offsets_[group + 1];
    }

    for (std::size_t group = 0; group < group_count_; ++group) {
        group_offsets_[group + 1] += group_offsets_[group];
    }

    grouped_corners_.resize(cornerCount);
    for (std::size_t corner = 0; corner < cornerCount; ++corner) {
        grouped_corners_[group_offsets_[corner_groups_[corner]]++] = static_cast<uint32_t>(corner);
    }

    /*
     * Insertion advances each start to its end; shift the ends back to recover starts.
     */
    std::move_backward(group_offsets_.begin(), group_offsets_.end() - 1, group_offsets_.end());
    group_offsets_[0] = 0u;
}

/**
 * @brief Builds the corner normals.
 * @param indexed Flag controlling indexed.
 */
void Mesh3DCreasedNormals::BuildCornerNormals(bool indexed) {
    normals_.assign(vertices_.size(), 0.0f);

    /*
     * Each serial pass or parallel range owns reusable scratch storage.
     */
    ForEachIndex(
        group_count_,
        [this,
         indexed,
         visited   = std::vector<bool>{},
         pending   = std::vector<std::size_t>{},
         component = std::vector<std::size_t>{},
         adjacency = std::vector<std::pair<uint32_t, uint32_t>>{}](std::size_t group) mutable {
            const std::size_t begin = group_offsets_[group];
            const std::size_t end   = group_offsets_[group + 1];
            visited.assign(end - begin, false);
            std::size_t remaining = end - begin;
            pending.reserve(end - begin);
            component.reserve(end - begin);

            /*
             * Two packed uint32 values per incidence: neighboring position group and corner slot.
             * Small fans keep the bounded scan without sorting or additional storage.
             */
            const bool useAdjacency = end - begin > 32U;
            if (useAdjacency) {
                adjacency.clear();
                adjacency.reserve((end - begin) * 2U);
                for (std::size_t position = begin; position < end; ++position) {
                    const uint32_t corner = grouped_corners_[position];
                    const uint32_t face   = corner / 3U;
                    if (face_areas_[face] == 0.0) {
                        continue;
                    }

                    for (uint32_t offset : {1U, 2U}) {
                        const uint32_t edge = corner_groups_[face * 3U + (corner + offset) % 3U];
                        adjacency.emplace_back(edge, static_cast<uint32_t>(position));
                    }
                }
                std::sort(adjacency.begin(), adjacency.end());
            }

            for (std::size_t seed = begin; seed < end; ++seed) {
                if (visited[seed - begin]) {
                    continue;
                }

                visited[seed - begin] = true;
                --remaining;
                pending.push_back(seed);
                component.clear();
                glm::vec3 sum(0.0f);

                while (!pending.empty()) {
                    const std::size_t current = pending.back();
                    pending.pop_back();
                    component.push_back(current);

                    const std::size_t corner = grouped_corners_[current];
                    const std::size_t face   = corner / 3;
                    const double      area   = face_areas_[face];
                    if (area == 0.0) {
                        continue;
                    }

                    const glm::vec3  unitNormal = ReadVector(&face_normals_, face);
                    const glm::dvec3 point      = ReadVector(&vertices_, corner);
                    const glm::dvec3 edge0 =
                        glm::dvec3(ReadVector(&vertices_, face * 3 + (corner + 1) % 3)) - point;
                    const glm::dvec3 edge1 =
                        glm::dvec3(ReadVector(&vertices_, face * 3 + (corner + 2) % 3)) - point;

                    /*
                     * Splitting a planar face must not change its share of a smooth normal.
                     */
                    const float angle =
                        static_cast<float>(std::atan2(area, glm::dot(edge0, edge1)));
                    sum += unitNormal * angle;

                    /*
                     * Every corner is already queued or processed; only the normal sum remains.
                     */
                    if (remaining == 0) {
                        continue;
                    }
                    const uint32_t edgeA = corner_groups_[face * 3 + (corner + 1) % 3];
                    const uint32_t edgeB = corner_groups_[face * 3 + (corner + 2) % 3];

                    const auto consider = [&](std::size_t candidate) {
                        if (visited[candidate - begin]) {
                            return;
                        }
                        const std::size_t candidateCorner = grouped_corners_[candidate];
                        const std::size_t candidateFace   = candidateCorner / 3;
                        if (face_areas_[candidateFace] == 0.0) {
                            return;
                        }
                        const uint32_t candidateA =
                            corner_groups_[candidateFace * 3 + (candidateCorner + 1) % 3];
                        const uint32_t candidateB =
                            corner_groups_[candidateFace * 3 + (candidateCorner + 2) % 3];
                        if (edgeA != candidateA && edgeA != candidateB && edgeB != candidateA &&
                            edgeB != candidateB) {
                            return;
                        }
                        const glm::vec3 candidateNormal = ReadVector(&face_normals_, candidateFace);
                        if (glm::dot(unitNormal, candidateNormal) + kDotEpsilon >= crease_dot_) {
                            visited[candidate - begin] = true;
                            --remaining;
                            pending.push_back(candidate);
                        }
                    };
                    if (!useAdjacency) {
                        for (std::size_t candidate = begin; candidate < end; ++candidate) {
                            consider(candidate);
                        }
                    } else {
                        /*
                         * Add angular indexing only if that topology becomes a measured
                         * bottleneck.
                         */
                        auto left = std::lower_bound(
                            adjacency.begin(), adjacency.end(), std::pair{edgeA, uint32_t{0}});
                        auto right = std::lower_bound(
                            adjacency.begin(), adjacency.end(), std::pair{edgeB, uint32_t{0}});

                        /*
                         * Merge in original corner order so accumulation and seam representatives
                         * remain bit-identical to the small-fan scan.
                         */
                        for (;;) {
                            const std::size_t a = left != adjacency.end() && left->first == edgeA
                                                      ? left->second
                                                      : end;
                            const std::size_t b = right != adjacency.end() && right->first == edgeB
                                                      ? right->second
                                                      : end;
                            const std::size_t candidate = std::min(a, b);
                            if (candidate == end) {
                                break;
                            }
                            if (a == candidate) {
                                ++left;
                            }
                            if (b == candidate) {
                                ++right;
                            }
                            consider(candidate);
                        }
                    }
                }

                const float sumLengthSquared = glm::dot(sum, sum);
                if (sumLengthSquared > kNormalEpsilonSquared) {
                    const glm::vec3 normal = sum / std::sqrt(sumLengthSquared);
                    for (const std::size_t current : component) {
                        const uint32_t corner = grouped_corners_[current];
                        WriteVector(&normals_, corner, normal);
                        if (indexed) {
                            const uint32_t representative = grouped_corners_[seed];

                            /*
                             * Exact-position smoothing also joins signed zero. Keep distinct bits
                             * when compacting so expanding the result reproduces every input
                             * corner.
                             */
                            if (std::memcmp(
                                    vertices_.data() + static_cast<std::size_t>(corner) * 3,
                                    vertices_.data() + static_cast<std::size_t>(representative) * 3,
                                    3 * sizeof(float)) == 0 &&
                                (opacities_.empty() ||
                                 opacities_[corner] == opacities_[representative]) &&
                                (paints_.empty() || std::equal(
                                                        paints_.data() + corner * 4U,
                                                        paints_.data() + corner * 4U + 4U,
                                                        paints_.data() + representative * 4U))) {
                                indices_[corner] = representative;
                            }
                        }
                    }
                }
            }
        });
}

}
