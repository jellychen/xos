/**
 * @file geometry-operations.cc
 * @brief Geometry conversion, morph channels, normal generation and affine edits.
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
 * @brief Expand one optional attribute into draw order.
 * @tparam T Single vertex attribute type.
 * @param stream Validated attribute values, or empty for a missing attribute.
 * @param indices Validated draw order, or empty for a sequential draw.
 * @return An independent stream preserving repeated vertex references.
 */
template <class T>
std::vector<T> ExpandAttribute(
    const std::vector<T>&          stream,
    std::span<const std::uint32_t> indices) {
    if (stream.empty() || indices.empty()) {
        return stream;
    }
    std::vector<T> result;
    result.reserve(indices.size());
    for (const auto index : indices) {
        result.push_back(stream[index]);
    }
    return result;
}

}  // namespace

/**
 * @brief Reuse the initial import checks and bound construction for runtime target changes.
 * @param targets Replacement streams indexed by the original vertices.
 * @return A detached geometry with fresh deformation metadata.
 */
std::shared_ptr<Geometry> Geometry::WithMorphTargets(std::span<const MorphTarget> targets) const {
    if (targets.size() > MorphWeights::capacity_) {
        throw std::length_error("Geometry has too many morph targets");
    }
    std::shared_ptr<Geometry> result;
    if (!points_.empty()) {
        result = std::make_shared<Geometry>(
            std::vector(points_),
            std::vector(point_uvs_),
            std::vector<MorphTarget>(targets.begin(), targets.end()));
    } else if (attributes_ && (Topology() == PrimitiveTopology::TRIANGLES || IsLine())) {
        /*
         * A loop already has a synthetic closing index. Pass just the authored
         * indices so the constructor can restore exactly one closing segment.
         */
        const auto& base = *attributes_;
        result           = std::make_shared<Geometry>(
            topology_,
            std::vector(base.vertices_),
            CopyAuthoredIndices(),
            std::vector(base.skin_),
            std::vector<MorphTarget>(targets.begin(), targets.end()),
            std::vector(base.secondary_uvs_),
            std::vector(base.colors_));
        result->attributes_->color_layer_name_ = base.color_layer_name_;
        result->attributes_->uv_layer_name_    = base.uv_layer_name_;
    } else {
        throw std::invalid_argument("This geometry cannot carry morph targets");
    }
    result->groups_     = groups_;
    result->draw_range_ = draw_range_;
    result->user_data_  = user_data_;
    return result;
}

/**
 * @brief Convert mesh attributes directly into the compact point layout.
 * @param useVertexUvs Include authored UVs only for materials that need them.
 * @return Point stream with the same draw range and morph channel indices.
 */
std::shared_ptr<Geometry> Geometry::ToPoints(bool useVertexUvs) const {
    if (Topology() != PrimitiveTopology::TRIANGLES || Vertices().empty() ||
        !SkinVertices().empty()) {
        throw std::invalid_argument("Point overlays require a nonempty unskinned triangle mesh");
    }
    const auto indices  = Indices();
    const auto vertices = Vertices();
    const auto colors   = Colors();
    const auto count    = indices.empty() ? vertices.size() : indices.size();
    /*
     * Repeated references contribute separately to blended sprites. Preserve
     * the original draw order without expanding unused normals or tangents.
     */
    std::vector<PointVertex> points;
    std::vector<Vec2>        uvs;
    points.reserve(count);
    if (useVertexUvs) {
        uvs.reserve(count);
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto index = indices.empty() ? i : indices[i];
        points.push_back({
            vertices[index].position_, colors.empty() ? Color{1, 1, 1, 1}
               : colors[index]
        });
        if (useVertexUvs) {
            uvs.push_back(vertices[index].uv_);
        }
    }
    /*
     * The source already stores deltas. Keep even normal-only slots so a
     * shared pose always addresses the same channel on the mesh and overlay.
     */
    std::vector<MorphTarget> targets;
    targets.reserve(MorphTargets().size());
    for (const auto& source : MorphTargets()) {
        targets.push_back(
            {.name_      = source.name_,
             .positions_ = ExpandAttribute(source.positions_, indices),
             .colors_    = ExpandAttribute(source.colors_, indices)});
    }
    auto result = std::make_shared<Geometry>(std::move(points), std::move(uvs), std::move(targets));
    result->draw_range_ = draw_range_;
    return result;
}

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
 * @brief Normalize even very small normals without manufacturing a normal for zero vectors.
 */
void Geometry::NormalizeNormals() const {
    RequireEditableVertices();
    auto next = staged_vertices_ ? *staged_vertices_ : attributes_->vertices_;
    for (auto& vertex : next) {
        vertex.normal_ = Store(Normalize(Read(vertex.normal_)));
    }
    SetVertices(next);
}

/**
 * @brief Recover the UV derivatives per triangle and orthogonalize the shared vertex frames.
 */
void Geometry::ComputeTangents() const {
    RequireEditableVertices();
    if (Topology() != PrimitiveTopology::TRIANGLES) {
        throw std::invalid_argument("Vertex tangents require a triangle geometry");
    }
    auto next = staged_vertices_ ? *staged_vertices_ : attributes_->vertices_;
    ValidateVertexAttributes(next);
    const auto              indices = Indices();
    const auto              count   = indices.empty() ? next.size() : indices.size();
    const auto              at = [&](std::size_t i) { return indices.empty() ? i : indices[i]; };
    std::vector<glm::dvec3> tangents(next.size(), glm::dvec3{0});
    std::vector<glm::dvec3> bitangents(next.size(), glm::dvec3{0});
    /*
     * Invert the 2D UV Jacobian for each face. Keep the signed determinant
     * so mirrored islands generate a negative bitangent sign. A collapsed UV
     * triangle must not contaminate adjacent faces sharing its vertices.
     */
    for (std::size_t i = 0; i < count; i += 3) {
        const auto   a  = at(i);
        const auto   b  = at(i + 1);
        const auto   c  = at(i + 2);
        const auto   uv = [&](std::size_t j) { return glm::dvec2{next[j].uv_.x_, next[j].uv_.y_}; };
        const auto   d1 = uv(b) - uv(a);
        const auto   d2 = uv(c) - uv(a);
        const double determinant = d1.x * d2.y - d1.y * d2.x;
        if (determinant == 0) {
            continue;
        }
        const auto origin    = Read(next[a].position_);
        const auto edge1     = Read(next[b].position_) - origin;
        const auto edge2     = Read(next[c].position_) - origin;
        const auto tangent   = (edge1 * d2.y - edge2 * d1.y) / determinant;
        const auto bitangent = (edge2 * d1.x - edge1 * d2.x) / determinant;
        for (const auto index : {a, b, c}) {
            tangents[index] += tangent;
            bitangents[index] += bitangent;
        }
    }
    /*
     * Gram-Schmidt removes any component along the shading normal. Publish
     * once, leaving previously recorded frames bound to their original data.
     */
    for (std::size_t i = 0; i < next.size(); ++i) {
        auto&      vertex  = next[i];
        const auto normal  = Normalize(Read(vertex.normal_));
        const auto tangent = tangents[i] - normal * glm::dot(normal, tangents[i]);
        if (glm::dot(normal, normal) == 0 || glm::dot(tangent, tangent) == 0) {
            vertex.tangent_      = {};
            vertex.tangent_sign_ = 0;
            continue;
        }
        vertex.tangent_      = Store(Normalize(tangent));
        vertex.tangent_sign_ = glm::dot(glm::cross(normal, tangent), bitangents[i]) < 0 ? -1 : 1;
    }
    SetVertices(next);
}

/**
 * @brief Expand every stream through the same index map to preserve per-corner bindings.
 * @return New geometry whose recorded data is independent of subsequent source edits.
 * @throws std::invalid_argument If the topology does not use vertex attributes.
 */
std::shared_ptr<Geometry> Geometry::ToNonIndexed() const {
    if (!attributes_ || (Topology() != PrimitiveTopology::TRIANGLES && !IsLine())) {
        throw std::invalid_argument("Index expansion requires triangle or line geometry");
    }
    auto indices = Indices();
    /*
     * The constructor will add a fresh closing reference to the new first
     * vertex. Expanding the old closing reference would add an extra segment.
     */
    if (Topology() == PrimitiveTopology::LINE_LOOP && !indices.empty()) {
        indices = indices.first(indices.size() - 1);
    }
    const auto expand = [&](const auto& stream) { return ExpandAttribute(stream, indices); };
    /*
     * Morph streams already contain deltas. Preserve the original absolute
     * flags separately so a later position edit still keeps absolute endpoints.
     */
    const auto&              streams = *attributes_;
    std::vector<MorphTarget> targets;
    targets.reserve(streams.morph_targets_.size());
    for (const auto& target : streams.morph_targets_) {
        targets.push_back(
            {.name_      = target.name_,
             .positions_ = expand(target.positions_),
             .normals_   = expand(target.normals_),
             .tangents_  = expand(target.tangents_),
             .colors_    = expand(target.colors_)});
    }
    auto geometry = std::make_shared<Geometry>(
        topology_,
        expand(streams.vertices_),
        std::vector<std::uint32_t>{},
        expand(streams.skin_),
        std::move(targets),
        expand(streams.secondary_uvs_),
        expand(streams.colors_));
    geometry->attributes_->absolute_morph_targets_ = streams.absolute_morph_targets_;
    geometry->attributes_->absolute_morph_colors_  = streams.absolute_morph_colors_;
    geometry->attributes_->color_layer_name_       = streams.color_layer_name_;
    geometry->attributes_->uv_layer_name_          = streams.uv_layer_name_;
    geometry->groups_                              = groups_;
    geometry->draw_range_                          = draw_range_;
    geometry->user_data_                           = user_data_;
    return geometry;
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
        vertex.position_ = Store(glm::dvec3{
            transform * glm::dvec4{Read(vertex.position_), 1}
        });
        vertex.normal_   = Store(Normalize(normalTransform * Read(vertex.normal_)));
        vertex.tangent_  = Store(Normalize(linear * Read(vertex.tangent_)));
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
 * @brief Rotate the local YZ plane around X.
 * @param radians Right-handed angle.
 */
void Geometry::RotateX(float radians) const {
    const float c = std::cos(radians);
    const float s = std::sin(radians);
    ApplyMatrix4({1, 0, 0, 0, 0, c, s, 0, 0, -s, c, 0, 0, 0, 0, 1});
}

/**
 * @brief Rotate the local ZX plane around Y.
 * @param radians Right-handed angle.
 */
void Geometry::RotateY(float radians) const {
    const float c = std::cos(radians);
    const float s = std::sin(radians);
    ApplyMatrix4({c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1});
}

/**
 * @brief Rotate the local XY plane around Z.
 * @param radians Right-handed angle.
 */
void Geometry::RotateZ(float radians) const {
    const float c = std::cos(radians);
    const float s = std::sin(radians);
    ApplyMatrix4({c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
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
