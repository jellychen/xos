/**
 * @file geometry-edits.cc
 * @brief Publish shared geometry edits and retain immutable native draw versions.
 */

#include "geometry.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Invalidate a static accumulation when any shared geometry publishes new vertices.
 */
std::atomic<std::uint64_t> geometryEditGeneration{0};

/**
 * @brief Check that a position or surface vector can be sent to the GPU.
 * @param value Geometry-local direction or position.
 * @return True when every component is finite.
 */
bool FiniteVector(const Vec3& value) noexcept {
    return std::isfinite(value.x_) && std::isfinite(value.y_) && std::isfinite(value.z_);
}

}  // namespace

/**
 * @brief Return the current generation for temporal frame planning.
 * @return Last published shared attribute generation.
 */
std::uint64_t Geometry::EditGeneration() noexcept {
    return geometryEditGeneration.load(std::memory_order_relaxed);
}

/**
 * @brief Start an editable triangle geometry with no visible elements.
 */
Geometry::Geometry() : attributes_(std::make_shared<Detail::GeometryAttributes>()) {
}

/**
 * @brief Start an internal header without a second attribute allocation.
 * @param kind Select construction for snapshots.
 */
Geometry::Geometry(HeaderKind kind) noexcept : frozen_(kind == HeaderKind::SNAPSHOT) {
}

/**
 * @brief Maintain the existing empty geometry entry point for application callers.
 * @return Editable geometry with zero visible elements.
 */
std::shared_ptr<const Geometry> Geometry::Create() {
    return std::make_shared<Geometry>();
}

/**
 * @brief Borrow a staging copy whose writes cannot affect existing frame packets.
 * @return Writable interleaved vertices until the next publish.
 */
std::span<Vertex> Geometry::EditVertices() const {
    RequireEditableVertices();
    if (!staged_vertices_) {
        staged_vertices_ = attributes_->vertices_;
    }
    return *staged_vertices_;
}

/**
 * @brief Validate and publish staged attributes or refresh the existing buffer identity.
 */
void Geometry::MarkNeedsUpdate() const {
    RequireEditableVertices();
    if (staged_vertices_) {
        const auto version = WithVertices(*staged_vertices_, 0);
        PublishAttributes(*version);
    } else {
        // Sharing the existing attribute payload avoids copying its contents for a forced upload.
        PrepareRenderSnapshot();
        geometryEditGeneration.fetch_add(1, std::memory_order_relaxed);
    }
}

/**
 * @brief Reuse a native identity until the geometry's attributes change.
 * @param geometry Shared source between application and scene nodes.
 * @return A stable per-version geometry for render packets.
 */
std::shared_ptr<const Geometry> Geometry::Snapshot(
    const std::shared_ptr<const Geometry>& geometry) noexcept {
    // Fixed primitives keep their original identity. Editable geometry already has a header,
    // so concurrent read-only scene recordings need no mutation or lazy allocation.
    return geometry && geometry->render_snapshot_ ? geometry->render_snapshot_ : geometry;
}

/**
 * @brief Reuse authored tangents or derive them from the original shared indices.
 * @param geometry Published geometry borrowed by the draw.
 * @return An immutable snapshot with the same vertex order and deformation streams.
 * @throws std::invalid_argument If the topology cannot provide a UV frame.
 */
std::shared_ptr<const Geometry> Geometry::TangentSnapshot(
    const std::shared_ptr<const Geometry>& geometry) {
    if (!geometry || geometry->Vertices().empty()) {
        return geometry;
    }
    if (geometry->Topology() != PrimitiveTopology::TRIANGLES) {
        throw std::invalid_argument("UV tangents require triangles");
    }
    auto& streams = *geometry->attributes_;
    std::call_once(streams.tangent_once_, [&] {
        /*
         * An authored frame owns its seam choices. Avoid a strong reference
         * back to the same revision when no derived stream is necessary.
         */
        if (std::ranges::any_of(streams.vertices_, [](const Vertex& v) {
                return v.tangent_sign_ != 0.f &&
                       (v.tangent_.x_ != 0.f || v.tangent_.y_ != 0.f || v.tangent_.z_ != 0.f);
            })) {
            return;
        }
        auto copy     = std::make_shared<Geometry>(*geometry);
        copy->frozen_ = false;
        copy->staged_vertices_.reset();
        copy->ComputeTangents();
        streams.tangent_snapshot_ = Snapshot(copy);
    });
    return streams.tangent_snapshot_ ? streams.tangent_snapshot_ : geometry;
}

/**
 * @brief Resolve a triangle list with an independent vertex for each face corner.
 * @param geometry Captured geometry with immutable vertex streams.
 * @return Cached expanded geometry, or the original when corner indices are already linear.
 * @throws std::invalid_argument If the requested indexed geometry is not a triangle mesh.
 */
std::shared_ptr<const Geometry> Geometry::CornerSnapshot(
    const std::shared_ptr<const Geometry>& geometry) {
    if (!geometry || geometry->Indices().empty()) {
        return geometry;
    }
    if (geometry->Topology() != PrimitiveTopology::TRIANGLES) {
        throw std::invalid_argument("Corner coordinates require triangles");
    }
    /*
     * A published version owns its own cache. An edit replaces the
     * attributes while queued draws keep the previous version alive.
     */
    auto& streams = *geometry->attributes_;
    std::call_once(streams.corner_once_, [&] {
        streams.corner_snapshot_ = Snapshot(geometry->ToNonIndexed());
    });
    return streams.corner_snapshot_;
}

/**
 * @brief Create one read-only header that shares the completed attributes without copying them.
 */
void Geometry::PrepareRenderSnapshot() const {
    auto snapshot               = std::shared_ptr<Geometry>{new Geometry{HeaderKind::SNAPSHOT}};
    snapshot->attributes_       = attributes_;
    snapshot->topology_         = topology_;
    snapshot->bounds_           = bounds_;
    snapshot->primitive_center_ = primitive_center_;
    render_snapshot_            = std::move(snapshot);
}

/**
 * @brief Verify that the object is a writable source using interleaved vertex attributes.
 */
void Geometry::RequireEditableVertices() const {
    if (frozen_ || !attributes_ || (topology_ != PrimitiveTopology::TRIANGLES && !IsLine())) {
        throw std::invalid_argument("Attribute edits require shared mesh or native line geometry");
    }
}

/**
 * @brief Validate all interleaved attributes before they reach an uploaded vertex stream.
 * @param vertices Candidate base attributes within an edited range.
 */
void Geometry::ValidateVertexAttributes(std::span<const Vertex> vertices) {
    if (!std::ranges::all_of(vertices, [](const Vertex& vertex) {
            return FiniteVector(vertex.position_) && FiniteVector(vertex.normal_) &&
                   FiniteVector(vertex.tangent_) && std::isfinite(vertex.tangent_sign_) &&
                   std::isfinite(vertex.uv_.x_) && std::isfinite(vertex.uv_.y_);
        })) {
        throw std::invalid_argument("Vertex attributes must be finite");
    }
}

/**
 * @brief Swap in the new buffer version after validation succeeds.
 * @param replacement Geometry carrying new immutable storage and derived bounds.
 */
void Geometry::PublishAttributes(const Geometry& replacement) const noexcept {
    staged_vertices_.reset();
    attributes_       = replacement.attributes_;
    bounds_           = replacement.bounds_;
    primitive_center_ = replacement.primitive_center_;
    render_snapshot_  = replacement.render_snapshot_;
    geometryEditGeneration.fetch_add(1, std::memory_order_relaxed);
}

/**
 * @brief Read the authored connectivity for a new revision.
 * @return Copy that excludes the generated closing index of a line loop.
 */
std::vector<std::uint32_t> Geometry::CopyAuthoredIndices() const {
    auto indices = attributes_->indices_;
    if (topology_ == PrimitiveTopology::LINE_LOOP && !indices.empty()) {
        indices.pop_back();
    }
    return indices;
}

/**
 * @brief Replace a local-space vector stream without touching the other vertex fields.
 * @param values One finite vector per vertex.
 * @param attribute Destination field in the interleaved vertex stream.
 */
void Geometry::SetVectorAttribute(std::span<const Vec3> values, Vec3 Vertex::* attribute) const {
    RequireEditableVertices();
    if (values.size() != Vertices().size() || !std::ranges::all_of(values, FiniteVector)) {
        throw std::invalid_argument("Geometry requires one finite vector per vertex");
    }
    auto vertices = attributes_->vertices_;
    for (std::size_t index = 0; index < values.size(); ++index) {
        vertices[index].*attribute = values[index];
    }
    PublishAttributes(*BuildVertexRevision(
        std::move(vertices),
        CopyAuthoredIndices(),
        std::vector{attributes_->secondary_uvs_},
        0,
        values.size()));
}

/**
 * @brief Publish new local-space positions without changing index order.
 * @param positions One local-space position per vertex.
 */
void Geometry::SetPositions(std::span<const Vec3> positions) const {
    SetVectorAttribute(positions, &Vertex::position_);
}

/**
 * @brief Publish a complete vertex normal stream.
 * @param normals One local-space normal per vertex.
 */
void Geometry::SetNormals(std::span<const Vec3> normals) const {
    SetVectorAttribute(normals, &Vertex::normal_);
}

/**
 * @brief Replace one primary or alternate texture coordinate stream.
 * @param coordinates One finite top-down texture coordinate per vertex.
 * @param channel Texture coordinate channel in [0, 3].
 */
void Geometry::SetUVs(std::span<const Vec2> coordinates, unsigned channel) const {
    RequireEditableVertices();
    if (channel > 3 || coordinates.size() != Vertices().size() ||
        !std::ranges::all_of(
            coordinates, [](Vec2 uv) { return std::isfinite(uv.x_) && std::isfinite(uv.y_); })) {
        throw std::invalid_argument(
            "Geometry requires one finite UV per vertex and channel 0 to 3");
    }
    auto vertices     = attributes_->vertices_;
    auto secondaryUvs = attributes_->secondary_uvs_;
    if (channel == 0) {
        // The primary UV remains interleaved with the base vertex attributes.
        for (std::size_t index = 0; index < coordinates.size(); ++index) {
            vertices[index].uv_ = coordinates[index];
        }
    } else {
        if (secondaryUvs.empty()) {
            // Preserve the shader's primary-UV fallback for channels that remain unauthored.
            secondaryUvs.reserve(vertices.size());
            for (const auto& vertex : vertices) {
                secondaryUvs.push_back({vertex.uv_, vertex.uv_, vertex.uv_});
            }
        }
        for (std::size_t index = 0; index < coordinates.size(); ++index) {
            secondaryUvs[index][channel - 1] = coordinates[index];
        }
    }
    PublishAttributes(*BuildVertexRevision(
        std::move(vertices), CopyAuthoredIndices(), std::move(secondaryUvs), 0, 0));
}

/**
 * @brief Patch shared vertices while retaining the topology and animation bindings.
 * @param vertices Replacement attributes in vertex order.
 * @param first First vertex to change.
 */
void Geometry::SetVertices(std::span<const Vertex> vertices, std::size_t first) const {
    RequireEditableVertices();
    if (!vertices.empty() || first > Vertices().size()) {
        PublishAttributes(*WithVertices(vertices, first));
    }
}

/**
 * @brief Publish new connectivity after validating every index against the vertex count.
 * @param indices Authored vertex order, or an empty span for unindexed drawing.
 */
void Geometry::SetIndices(std::span<const std::uint32_t> indices) const {
    RequireEditableVertices();
    PublishAttributes(*BuildVertexRevision(
        std::vector{attributes_->vertices_},
        std::vector<std::uint32_t>(indices.begin(), indices.end()),
        std::vector{attributes_->secondary_uvs_},
        0,
        0));
}

/**
 * @brief Validate and publish a complete vertex and index replacement together.
 * @param vertices Candidate base attribute stream.
 * @param indices Candidate index order, or empty for sequential vertices.
 */
void Geometry::SetData(std::span<const Vertex> vertices, std::span<const std::uint32_t> indices)
    const {
    RequireEditableVertices();
    ValidateVertexAttributes(vertices);
    const auto& streams = *attributes_;
    const bool  resized = vertices.size() != streams.vertices_.size();
    if (resized && (!streams.skin_.empty() || !streams.morph_targets_.empty() ||
                    !streams.secondary_uvs_.empty() || !streams.colors_.empty())) {
        throw std::invalid_argument(
            "Changing the vertex count requires geometry without auxiliary streams");
    }
    PublishAttributes(*BuildVertexRevision(
        std::vector<Vertex>(vertices.begin(), vertices.end()),
        std::vector<std::uint32_t>(indices.begin(), indices.end()),
        std::vector{streams.secondary_uvs_},
        0,
        resized ? 0 : vertices.size()));
}

/**
 * @brief Publish a UV name without mutating the stream owned by a queued frame.
 * @param name Primary layer name to copy, defaulting to UV0.
 * @throws std::invalid_argument For an invalid name or read-only mesh.
 */
void Geometry::SetUvLayerName(std::string_view name) const {
    RequireEditableVertices();
    if (name.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("Invalid primary UV name");
    }
    const auto layer = name.empty() ? std::string_view{"UV0"} : name;
    if (layer == UvLayerName()) {
        return;
    }

    /*
     * Keep the old name and derived tangent cache attached to the previous
     * geometry revision. Existing snapshots remain valid across renames.
     */
    auto revision = BuildVertexRevision(
        std::vector{attributes_->vertices_},
        CopyAuthoredIndices(),
        std::vector{attributes_->secondary_uvs_},
        0,
        0);
    revision->attributes_->uv_layer_name_ = layer;
    PublishAttributes(*revision);
}

/**
 * @brief Validate a color stream and publish its name and values atomically with the new mesh.
 * @param colors Borrowed linear vertex colors, or empty to remove the active stream.
 * @param name Borrowed name, with an empty name selecting Color.
 * @throws std::invalid_argument For an invalid name, stream or geometry revision.
 */
void Geometry::SetColors(std::span<const Color> colors, std::string_view name) const {
    RequireEditableVertices();
    if (name.find('\0') != std::string_view::npos ||
        (!colors.empty() && colors.size() != Vertices().size()) ||
        std::ranges::any_of(colors, [](Color v) {
            return !std::isfinite(v.r_) || !std::isfinite(v.g_) || !std::isfinite(v.b_) ||
                   !std::isfinite(v.a_);
        })) {
        throw std::invalid_argument("Invalid geometry color attribute");
    }
    if (colors.empty() && std::ranges::any_of(MorphTargets(), [](const MorphTarget& target) {
            return !target.colors_.empty();
        })) {
        throw std::invalid_argument("Color morphs require an active base stream");
    }
    auto revision = BuildVertexRevision(
        std::vector{attributes_->vertices_},
        CopyAuthoredIndices(),
        std::vector{attributes_->secondary_uvs_},
        0,
        0,
        colors);
    revision->attributes_->color_layer_name_ = name.empty() ? "Color" : name;
    PublishAttributes(*revision);
}

}  // namespace XOS::Nerion
