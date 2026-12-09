/**
 * @file geometry-operations.cc
 * @brief Normal generation and direct affine edits of vertex geometry.
 */

#include "geometry.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Read a public coordinate into double-precision working math.
 * @param value Position, unit direction, or arbitrary surface vector.
 * @return GLM representation.
 */
[[nodiscard]] glm::dvec3 Read(Vec3 value) noexcept {
    return {value.x_, value.y_, value.z_};
}

/**
 * @brief Pack a generated vector into the float vertex stream.
 * @param value Computed local-space vertex attribute.
 * @return Public XYZ value checked for finiteness during publication.
 */
[[nodiscard]] Vec3 Store(const glm::dvec3& value) noexcept {
    return {float(value.x), float(value.y), float(value.z)};
}

/**
 * @brief Normalize a direction unless no contributing geometry supplied one.
 * @param value Normal or tangent vector to normalize.
 * @return Unit vector or the original zero vector.
 */
[[nodiscard]] glm::dvec3 Normalize(const glm::dvec3& value) noexcept {
    return glm::dot(value, value) == 0 ? value : glm::normalize(value);
}

}  // namespace

/**
 * @brief Recompute smooth indexed normals or flat unindexed normals.
 */
void Geometry::ComputeVertexNormals() const {
    RequireEditableVertices();
    if (Topology() != PrimitiveTopology::TRIANGLES) {
        throw std::invalid_argument("Vertex normals require a triangle geometry");
    }
    auto                    vertices = EditVertices();
    std::vector<glm::dvec3> normals(vertices.size());
    const auto              indices = Indices();
    const auto              count   = indices.empty() ? vertices.size() : indices.size();
    const auto              at = [&](std::size_t i) { return indices.empty() ? i : indices[i]; };
    // Area weighting follows from summing unnormalized face cross products.
    for (std::size_t i = 0; i < count; i += 3) {
        const auto a = at(i);
        const auto b = at(i + 1);
        const auto c = at(i + 2);
        const auto p = Read(vertices[a].position_);
        const auto normal =
            glm::cross(Read(vertices[b].position_) - p, Read(vertices[c].position_) - p);
        normals[a] += normal;
        normals[b] += normal;
        normals[c] += normal;
    }
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        vertices[i].normal_ = Store(Normalize(normals[i]));
    }
    MarkNeedsUpdate();
}

/**
 * @brief Apply an affine edit to a rigid geometry's positions and surface frame.
 * @param matrix Column-major affine transform in local units.
 */
void Geometry::ApplyMatrix4(const std::array<float, 16>& matrix) const {
    RequireEditableVertices();
    if (!SkinVertices().empty() || !MorphTargets().empty()) {
        throw std::invalid_argument("ApplyMatrix4 requires an undeformed geometry");
    }
    if (!std::ranges::all_of(matrix, [](float value) { return std::isfinite(value); }) ||
        matrix[3] != 0 || matrix[7] != 0 || matrix[11] != 0 || matrix[15] != 1) {
        throw std::invalid_argument("Geometry matrix must be finite and affine");
    }
    const glm::dmat4 transform{glm::make_mat4(matrix.data())};
    const glm::dmat3 linear{transform};
    const auto       determinant = glm::determinant(linear);
    if (determinant == 0 || !std::isfinite(determinant)) {
        throw std::invalid_argument("Geometry matrix must have an invertible linear part");
    }
    const auto normalTransform = glm::transpose(glm::inverse(linear));
    // Work on a separate copy so a rejected affine result cannot damage pending application edits.
    auto next = staged_vertices_ ? *staged_vertices_ : attributes_->vertices_;
    for (auto& vertex : next) {
        vertex.position_ = Store(
            glm::dvec3{
                transform * glm::dvec4{Read(vertex.position_), 1}
        });
        vertex.normal_  = Store(Normalize(normalTransform * Read(vertex.normal_)));
        vertex.tangent_ = Store(Normalize(linear * Read(vertex.tangent_)));
        if (determinant < 0) {
            vertex.tangent_sign_ = -vertex.tangent_sign_;
        }
    }
    SetVertices(next);
}

/**
 * @brief Translate a rigid geometry in local space.
 * @param x Distance along local X.
 * @param y Distance along local Y.
 * @param z Distance along local Z.
 */
void Geometry::Translate(float x, float y, float z) const {
    ApplyMatrix4({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1});
}

/**
 * @brief Scale a rigid geometry and transform its normals.
 * @param x Local X scale.
 * @param y Local Y scale.
 * @param z Local Z scale.
 */
void Geometry::Scale(float x, float y, float z) const {
    ApplyMatrix4({x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0, 0, 0, 0, 1});
}

/**
 * @brief Center the current local vertex bounds on the origin.
 */
void Geometry::Center() const {
    RequireEditableVertices();
    const auto vertices =
        staged_vertices_ ? std::span<const Vertex>{*staged_vertices_} : Vertices();
    if (vertices.empty()) {
        return;
    }
    auto low  = Read(vertices.front().position_);
    auto high = low;
    for (const auto& vertex : vertices) {
        const auto p = Read(vertex.position_);
        for (unsigned axis = 0; axis < 3; ++axis) {
            low[axis]  = std::min(low[axis], p[axis]);
            high[axis] = std::max(high[axis], p[axis]);
        }
    }
    const auto offset = Store(-0.5 * (low + high));
    Translate(offset.x_, offset.y_, offset.z_);
}

}  // namespace XOS::Nerion
