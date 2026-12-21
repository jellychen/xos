/**
 * @file geometry.h
 * @brief Shared geometry with stable per-frame attribute snapshots.
 */

#ifndef NXR_RENDER_SCENE_GEOMETRY_H
#define NXR_RENDER_SCENE_GEOMETRY_H

#include "../core/color.h"
#include "../renderable/point-vertex.h"
#include "../renderable/line-segment.h"
#include "../renderable/projected-gaussian.h"
#include "vertex.h"
#include "skin-vertex.h"
#include "morph-target.h"
#include "primitive-topology.h"
#include "geometry-attributes.h"
#include "geometry-bounds.h"
#include "geometry-group.h"
#include "morph-weights.h"
#include "draw-range.h"
#include "extrude-options.h"

#include <any>
#include <array>
#include <cstdint>
#include <functional>
#include <numbers>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace XOS::Nerion {

namespace Detail {
class Compositor;
}

/**
 * @brief Share geometry among Mesh or Points instances to reuse the same GPU allocation.
 */
class Geometry {
public:

    /**
     * @brief Construct an empty editable triangle geometry.
     * @details Fill it with SetData before rendering.
     */
    Geometry();

    /**
     * @brief Release the render header and authored streams of this geometry.
     */
    virtual ~Geometry() = default;

    /**
     * @brief Copy the current immutable streams into an independently editable header.
     * @param other Geometry whose shape and draw metadata are copied.
     */
    Geometry(const Geometry& other) = default;

    /**
     * @brief Copy another geometry's current data and independent draw metadata.
     * @param other Source geometry.
     * @return This geometry.
     */
    Geometry& operator=(const Geometry& other) = default;

    /**
     * @brief Move assembled storage without relocating its vertex or index buffers.
     * @param other Source geometry, which can be reassigned or destroyed after the move.
     */
    Geometry(Geometry&& other) noexcept = default;

    /**
     * @brief Move assembled storage from an existing detached geometry value.
     * @param other Source geometry.
     * @return This geometry.
     */
    Geometry& operator=(Geometry&& other) noexcept = default;

    /**
     * @brief Stage interleaved vertex edits without changing the active render version.
     * @return Writable vertex span until the next successful geometry publication.
     * @details Edit between frames, then call MarkNeedsUpdate to publish the staged changes.
     * An immediate setter such as SetPositions publishes its own version and clears the stage.
     */
    [[nodiscard]] std::span<Vertex> EditVertices() const;

    /**
     * @brief Publish staged vertex changes or request a refresh of the existing native buffers.
     * @details Invalid staged data leaves already published draws and GPU data unchanged.
     */
    void MarkNeedsUpdate() const;

    /**
     * @brief Rebuild normals by averaging triangle cross products at shared indices.
     * @details Consecutive unindexed triangles get flat normals. Publishes all staged vertex edits.
     */
    void ComputeVertexNormals() const;

    /**
     * @brief Normalize each nonzero vertex normal, preserving missing normals.
     * @details Includes pending edits and publishes the entire result in one revision.
     */
    void NormalizeNormals() const;

    /**
     * @brief Generate unit tangents and handedness from positions, UVs and normals.
     * @details Call after ComputeVertexNormals or assigning normals. Shared indices
     * accumulate face derivatives. Split UV seams before computing a tangent frame.
     * Degenerate UVs and missing normals leave a zero tangent for the shader fallback.
     * @throws std::invalid_argument If the geometry is frozen or does not contain triangles.
     */
    void ComputeTangents() const;

    /**
     * @brief Expand indexed triangles or lines into independent vertices in draw order.
     * @return An editable geometry with the published attributes, skin, Morph bindings,
     * UV channels, colors, material groups, draw range and user data of the source.
     * @details Publish pending vertex edits first. Closed loops retain the renderer's
     * generated closing index. Editing the returned geometry never changes the original.
     * @throws std::invalid_argument For points, wide lines and other instance streams.
     */
    [[nodiscard]] std::shared_ptr<Geometry> ToNonIndexed() const;

    /**
     * @brief Create an independent geometry with a new set of deformation channels.
     * @param targets Relative or absolute targets in base vertex order. Pass {} to remove them.
     * @return Triangle, native line or point geometry retaining draw ranges and base attributes.
     * @throws std::invalid_argument If a stream is invalid or this topology cannot morph.
     * @throws std::length_error If the target count exceeds MorphWeights::capacity_.
     */
    [[nodiscard]] std::shared_ptr<Geometry> WithMorphTargets(
        std::span<const MorphTarget> targets) const;

    /**
     * @brief Expand a triangle draw into sprites in the same index order.
     * @param useVertexUvs Use authored UVs instead of addressing a full sprite at each point.
     * @return Point geometry with position and color targets in the original channel order.
     * @throws std::invalid_argument If the source is empty, skinned or not a triangle mesh.
     */
    [[nodiscard]] std::shared_ptr<Geometry> ToPoints(bool useVertexUvs = false) const;

    /**
     * @brief Bake an affine column-major transform into an undeformed mesh or native line.
     * @param matrix Finite nonsingular matrix to apply to positions, normals and tangents.
     * @details Use a node transform for skinned and Morph geometry. This publishes vertex data.
     */
    void ApplyMatrix4(const std::array<float, 16>& matrix) const;

    /**
     * @brief Bake a translation into the geometry and publish the new bounds.
     * @param x X offset in local units.
     * @param y Y offset in local units.
     * @param z Z offset in local units.
     */
    void Translate(float x, float y, float z) const;

    /**
     * @brief Rotate rigid vertices and their surface frames around local X.
     * @param radians Finite right-handed rotation angle in radians.
     * @throws std::invalid_argument For a nonfinite angle or a non-rigid mesh.
     */
    void RotateX(float radians) const;

    /**
     * @brief Rotate rigid vertices and their surface frames around local Y.
     * @param radians Finite right-handed rotation angle in radians.
     * @throws std::invalid_argument For a nonfinite angle or a non-rigid mesh.
     */
    void RotateY(float radians) const;

    /**
     * @brief Rotate rigid vertices and their surface frames around local Z.
     * @param radians Finite right-handed rotation angle in radians.
     * @throws std::invalid_argument For a nonfinite angle or a non-rigid mesh.
     */
    void RotateZ(float radians) const;

    /**
     * @brief Bake a nonsingular scale and publish the updated surface frame.
     * @param x Scale along X.
     * @param y Scale along Y.
     * @param z Scale along Z.
     */
    void Scale(float x, float y, float z) const;

    /**
     * @brief Move the midpoint of an undeformed geometry's local bounds to the origin.
     */
    void Center() const;

    /**
     * @brief Optional TEXCOORD_1 through TEXCOORD_3 for one vertex.
     */
    using SecondaryUv = std::array<Vec2, 3>;

    /**
     * @brief Create empty triangle geometry ready for the first SetData call.
     * @return Shared geometry that draws zero elements until populated.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Create();

    /**
     * @brief Replace every mesh or native line position. All owners see it on their next draw.
     * @param positions One finite local-space position per current vertex.
     * @details Edit between recordings on all renderers using this geometry. Pending GPU work
     * can continue using its old version. Bounds and absolute morph targets update together.
     */
    void SetPositions(std::span<const Vec3> positions) const;

    /**
     * @brief Publish a replacement for the active linear RGBA vertex stream.
     * @param colors One value per vertex, copied before returning. Empty clears the stream.
     * @param name Name to copy into this revision. Empty selects the default name Color.
     * @throws std::invalid_argument For a frozen mesh, mismatched or nonfinite colors,
     * a null byte in the name, or removal of a base stream used by color morphs.
     */
    void SetColors(std::span<const Color> colors, std::string_view name = "Color") const;

    /**
     * @brief Identify the color stream for named graph reads.
     * @return Name borrowed until the next edit, or empty if no color is available.
     */
    [[nodiscard]] std::string_view ColorLayerName() const noexcept {
        return Colors().empty() ? std::string_view{}
                                : std::string_view{attributes_->color_layer_name_};
    }

    /**
     * @brief Replace every mesh or native line normal without changing the other streams.
     * @param normals One finite local-space normal per current vertex. Zero requests a flat normal.
     */
    void SetNormals(std::span<const Vec3> normals) const;

    /**
     * @brief Replace one texture coordinate channel for all owners of this geometry.
     * @param coordinates One finite top-down UV per current vertex.
     * @param channel Texture coordinate set from zero through three.
     */
    void SetUVs(std::span<const Vec2> coordinates, unsigned channel = 0) const;

    /**
     * @brief Rename the primary UV layer used for named tangent reads.
     * @param name Copied layer name, or empty to restore UV0.
     * @throws std::invalid_argument For frozen geometry or a name containing a null byte.
     */
    void SetUvLayerName(std::string_view name) const;

    /**
     * @brief Identify the primary texture coordinates for named tangent reads.
     * @return Borrowed name until the next edit. Empty for non-mesh geometry.
     */
    [[nodiscard]] std::string_view UvLayerName() const noexcept {
        return attributes_ ? std::string_view{attributes_->uv_layer_name_} : std::string_view{};
    }

    /**
     * @brief Replace a range of interleaved vertices in place in the shared scene geometry.
     * @param vertices Finite attributes in their existing index order.
     * @param first First vertex assigned by this edit.
     * @details Use Mesh::SetVertices for an edit local to one mesh.
     */
    void SetVertices(std::span<const Vertex> vertices, std::size_t first = 0) const;

    /**
     * @brief Replace the index order while preserving attributes and animation bindings.
     * @param indices Zero-based indices. Pass an empty span to draw in vertex order.
     * @details Connectivity is checked before publication. Draw ranges and material groups
     * still address the new element order.
     */
    void SetIndices(std::span<const std::uint32_t> indices) const;

    /**
     * @brief Replace vertices and connectivity in one shared edit, including a size change.
     * @param vertices Complete interleaved vertex data.
     * @param indices Zero-based indices, or empty for sequential vertices.
     * @details A size change requires geometry without attached skin, morph, extra UV or color
     * streams. Edits with the same vertex count retain those streams and their bindings.
     */
    void SetData(std::span<const Vertex> vertices, std::span<const std::uint32_t> indices = {})
        const;

    /**
     * @brief Resolve UV tangents on demand without mutating the source mesh.
     * @param geometry Published triangle geometry, optionally with authored tangents.
     * @return The input or an immutable generated frame cached per attribute revision.
     * @throws std::invalid_argument For a non-triangle geometry.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> TangentSnapshot(
        const std::shared_ptr<const Geometry>& geometry);

    /**
     * @brief Resolve a triangle list with an independent vertex for each face corner.
     * @param geometry Captured geometry with immutable vertex streams.
     * @return Cached expanded geometry, or the original when corner indices are already linear.
     * @throws std::invalid_argument If the requested indexed geometry is not a triangle mesh.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> CornerSnapshot(
        const std::shared_ptr<const Geometry>& geometry);

    /**
     * @brief Retain the immutable vertex data used for an individual recorded draw.
     * @param geometry Borrowed shared source, or an empty handle.
     * @return A cached snapshot that holds its attributes even after the source is edited.
     * @details Keep the source for subsequent edits and for draw-range and group settings.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Snapshot(
        const std::shared_ptr<const Geometry>& geometry) noexcept;

    /**
     * @brief Select the source interval drawn by every mesh or primitive sharing this geometry.
     * @param first First index, vertex, point, or wide-line instance.
     * @param count Number of elements. Use zero to hide the geometry or DrawRange::all_ for the
     * rest.
     * @details The next scene recording takes a snapshot. Buffer ownership, morph indices and
     *          uploaded attributes are all independent of this setting.
     */
    void SetDrawRange(std::uint32_t first, std::uint32_t count = DrawRange::all_) const noexcept;

    /**
     * @brief Read the current selection clamped to the authored element count.
     * @return A single interval suitable for recording into a View.
     */
    [[nodiscard]] DrawRange GetDrawRange() const noexcept;

    /**
     * @brief Assign a material slot to a range of triangle indices or vertices.
     * @param first First element in the geometry's authored order.
     * @param count Number of elements, or DrawRange::all_ to include the remaining elements.
     * @param materialIndex Index in Mesh::materials_ for this range.
     * @details Edit groups on the submission thread between frames. Existing GPU buffers remain
     * valid. Meshes with a single material render the ordinary draw range.
     */
    void AddGroup(std::uint32_t first, std::uint32_t count, std::uint32_t materialIndex = 0) const;

    /**
     * @brief Remove all material intervals for meshes sharing this geometry.
     */
    void ClearGroups() const noexcept {
        groups_.clear();
    }

    /**
     * @brief Borrow the authored material intervals in addition order until the next edit.
     */
    [[nodiscard]] std::span<const GeometryGroup> Groups() const noexcept {
        return groups_;
    }

    /**
     * @brief Count vertices, indices or instances in the source order exposed to applications.
     * @return The number of elements, excluding the generated closure of a line loop.
     */
    [[nodiscard]] std::uint32_t DrawElementCount() const noexcept;

    /**
     * @brief Get the source connectivity used to construct this geometry.
     * @return Immutable topology shared by all instances.
     */
    [[nodiscard]] PrimitiveTopology Topology() const noexcept {
        return topology_;
    }

    /**
     * @brief Borrow the finite bounds of the current vertices or stroke endpoints.
     * @return Local bounds when available for this geometry.
     */
    [[nodiscard]] const std::optional<GeometryBounds>& LocalBounds() const noexcept {
        return bounds_;
    }

    /**
     * @brief Enclose deformed triangles using the extrema cached at geometry creation.
     * @param weights Resolved coefficients in target order, or empty for the neutral shape.
     * @return Conservative local extent, or empty if the triangle positions are unbounded.
     */
    [[nodiscard]] std::optional<GeometryBounds> TriangleBoundsForMorph(
        std::span<const float> weights) const noexcept;

    /**
     * @brief Check for open or closed connected paths.
     * @return True if the native draw uses consecutive line vertices.
     */
    [[nodiscard]] bool UsesLineStrip() const noexcept {
        return topology_ == PrimitiveTopology::LINE_STRIP ||
               topology_ == PrimitiveTopology::LINE_LOOP;
    }

    /**
     * @brief Check for native line geometry.
     * @return True for independent segments or connected paths.
     */
    [[nodiscard]] bool IsLine() const noexcept {
        return topology_ == PrimitiveTopology::LINE_SEGMENTS || UsesLineStrip();
    }

    /**
     * @brief Store explicit wide-line segments and compute their cumulative dash distances.
     * @param segments Endpoints and linear tints, retained in the supplied order.
     */
    explicit Geometry(std::vector<LineSegment>&& segments);

    /**
     * @brief Borrow immutable per-instance endpoint data.
     * @return Empty span for geometry using other native topologies.
     */
    [[nodiscard]] std::span<const LineSegment> WideLineSegments() const noexcept {
        return wide_segments_;
    }

    /**
     * @brief Instance count of each full page in the ordered wide-line buffer.
     */
    static constexpr std::uint32_t kWideLineBoundsPageSize = 2048;

    /**
     * @brief Borrow one immutable endpoint box per consecutive page of wide-line instances.
     * @return Empty when the whole geometry fits in one page or uses another topology.
     */
    [[nodiscard]] std::span<const GeometryBounds> WideLinePageBounds() const noexcept {
        return wide_line_page_bounds_;
    }

    /**
     * @brief Return the local axes that vary between the endpoints of any wide line segment.
     * @return A bit mask with X, Y and Z in bits zero through two.
     */
    [[nodiscard]] unsigned WideLineVaryingAxes() const noexcept {
        return wide_line_varying_axes_;
    }

    /**
     * @brief Check whether a wide-line packet carries any connected endpoints.
     * @return True when at least one endpoint references an adjacent segment.
     */
    [[nodiscard]] bool WideLineHasJoins() const noexcept {
        return wide_line_has_joins_;
    }

    /**
     * @brief Own compact splat instances sorted by the receiving camera.
     * @param splats Projected, visible instances, farthest first.
     * @param center Object-space sort center of the cloud.
     */
    Geometry(std::vector<ProjectedGaussian>&& splats, Vec3 center);

    /**
     * @brief Borrow this geometry's Gaussian instance stream.
     * @return Empty for other primitive types.
     */
    [[nodiscard]] std::span<const ProjectedGaussian> GaussianInstances() const noexcept {
        return gaussians_;
    }

    /**
     * @brief Take ownership of a nonempty point cloud with one record per sprite.
     * @param points Interleaved positions and colors, to be shared by Points objects.
     */
    explicit Geometry(std::vector<PointVertex>&& points);

    /**
     * @brief Take ownership of a point cloud whose maps use authored coordinates.
     * @param points Interleaved positions and colors, to be shared by Points objects.
     * @param pointUvs Optional top-down texture coordinates, one per point.
     */
    Geometry(std::vector<PointVertex>&& points, std::vector<Vec2>&& pointUvs);

    /**
     * @brief Take ownership of base point data and its morph targets.
     * @param points Interleaved positions and colors shared across instances.
     * @param pointUvs Optional top-down texture coordinates in point order.
     * @param morphTargets Named positions and colors in weight order, as deltas or target values.
     */
    Geometry(
        std::vector<PointVertex>&& points,
        std::vector<Vec2>&&        pointUvs,
        std::vector<MorphTarget>&& morphTargets);

    /**
     * @brief Borrow compact point records for the lifetime of the geometry.
     * @return Empty span for triangle geometry.
     */
    [[nodiscard]] std::span<const PointVertex> PointVertices() const noexcept {
        return points_;
    }

    /**
     * @brief Number of authored points covered by each leaf in the point bounds tree.
     */
    static constexpr std::uint32_t kPointBoundsPageSize = 1024;

    /**
     * @brief Borrow the breadth-first bounds tree for consecutive runs of point vertices.
     * @return Empty for a one-page cloud or for other primitive types.
     */
    [[nodiscard]] std::span<const GeometryBounds> PointBoundsTree() const noexcept {
        return point_bounds_tree_;
    }

    /**
     * @brief Borrow the optional per-point UV stream for the lifetime of this geometry.
     * @return Empty span when maps use the coordinates within each sprite.
     */
    [[nodiscard]] std::span<const Vec2> PointUvs() const noexcept {
        return point_uvs_;
    }

    /**
     * @brief Return the center of the point bounds cached at construction.
     * @return Local-space sorting origin for a point draw.
     */
    [[nodiscard]] Vec3 PointCenter() const noexcept {
        return primitive_center_;
    }

    /**
     * @brief Return the cached local-space origin used for depth sorting.
     * @return Local bounds midpoint, or the primitive's fallback sorting origin.
     */
    [[nodiscard]] Vec3 SortCenter() const noexcept {
        return bounds_ ? bounds_->center_ : primitive_center_;
    }

    /**
     * @brief Take ownership of a nonempty triangle list, with three vertices per triangle.
     * @param triangles Triangle data laid out in groups of three vertices.
     */
    explicit Geometry(std::vector<Vertex>&& triangles);

    /**
     * @brief Copy a borrowed triangle list so the caller can retain its vertex array.
     */
    explicit Geometry(const std::vector<Vertex>& triangles);

    /**
     * @brief Build geometry from an indexed triangle primitive, such as one decoded from glTF.
     * @param vertices Vertex attributes addressed by each index.
     * @param indices Nonempty sequence of indices in groups of three.
     * @throws std::invalid_argument If a triangle is incomplete or an index is out of range.
     */
    Geometry(std::vector<Vertex>&& vertices, std::vector<std::uint32_t>&& indices);

    /**
     * @brief Copy borrowed indexed geometry into immutable storage.
     */
    Geometry(const std::vector<Vertex>& vertices, const std::vector<std::uint32_t>& indices);

    /**
     * @brief Build triangles with one skin influence record per vertex.
     * @param vertices Geometry attributes in draw order.
     * @param indices Triangle indices, or empty for consecutive vertices.
     * @param skin Joint influences in the same order as vertices.
     */
    Geometry(
        std::vector<Vertex>&&        vertices,
        std::vector<std::uint32_t>&& indices,
        std::vector<SkinVertex>&&    skin);

    /**
     * @brief Copy borrowed vertex, index and skin arrays into immutable storage.
     */
    Geometry(
        const std::vector<Vertex>&        vertices,
        const std::vector<std::uint32_t>& indices,
        const std::vector<SkinVertex>&    skin);

    /**
     * @brief Build triangles with optional deformation, alternate UVs and linear colors.
     * @param vertices Geometry attributes in draw order.
     * @param indices Triangle indices, or empty for consecutive vertices.
     * @param skin Joint influences in the same order as vertices.
     * @param morphTargets Relative or absolute attributes in the model's target order.
     * @param secondaryUvs Alternate coordinates in vertex order, or empty for primary UV only.
     * @param colors Linear RGBA multipliers in vertex order, or empty for white.
     */
    Geometry(
        std::vector<Vertex>&&        vertices,
        std::vector<std::uint32_t>&& indices,
        std::vector<SkinVertex>&&    skin,
        std::vector<MorphTarget>&&   morphTargets,
        std::vector<SecondaryUv>&&   secondaryUvs = {},
        std::vector<Color>&&         colors       = {});

    /**
     * @brief Create shared vertices with explicit triangle or line connectivity.
     * @param topology Triangle list, line segments, line strip, or line loop.
     * @param vertices Local positions and primary UVs in accessor order.
     * @param indices Optional index order. An empty span addresses vertices sequentially.
     * @param skin Optional triangle skin stream.
     * @param morphTargets Relative or absolute targets sharing the vertex order.
     * @param secondaryUvs Optional UV1 through UV3 data.
     * @param colors Optional linear color and alpha multipliers.
     * @throws std::invalid_argument If the element count or attribute order is invalid.
     * @details Line loops append the first vertex to the native index buffer at construction.
     */
    Geometry(
        PrimitiveTopology            topology,
        std::vector<Vertex>&&        vertices,
        std::vector<std::uint32_t>&& indices      = {},
        std::vector<SkinVertex>&&    skin         = {},
        std::vector<MorphTarget>&&   morphTargets = {},
        std::vector<SecondaryUv>&&   secondaryUvs = {},
        std::vector<Color>&&         colors       = {});

    /**
     * @brief Borrow the immutable alternate coordinate stream.
     * @return Empty span if the geometry only supplies its primary UV.
     */
    [[nodiscard]] std::span<const SecondaryUv> SecondaryUvs() const noexcept {
        return attributes_ ? std::span<const SecondaryUv>{attributes_->secondary_uvs_}
                           : std::span<const SecondaryUv>{};
    }

    /**
     * @brief Borrow immutable linear RGBA multipliers for base color and coverage.
     * @return Empty span when all vertices use white.
     */
    [[nodiscard]] std::span<const Color> Colors() const noexcept {
        return attributes_ ? std::span<const Color>{attributes_->colors_}
                           : std::span<const Color>{};
    }

    /**
     * @brief Borrow the joint attribute stream, which is empty for rigid geometry.
     */
    [[nodiscard]] std::span<const SkinVertex> SkinVertices() const noexcept {
        return attributes_ ? std::span<const SkinVertex>{attributes_->skin_}
                           : std::span<const SkinVertex>{};
    }

    /**
     * @brief Read the smallest joint palette that covers every index in the skin stream.
     * @return Zero for geometry without a skin stream, otherwise the greatest index plus one.
     */
    [[nodiscard]] unsigned RequiredJointCount() const noexcept {
        return attributes_ ? attributes_->required_joint_count_ : 0;
    }

    /**
     * @brief Borrow local bounds of the vertices that receive a positive weight from each joint.
     * @return Empty when the skin cannot be bounded, or one optional extent per indexed joint.
     */
    [[nodiscard]] std::span<const std::optional<GeometryBounds>> SkinJointBounds() const noexcept {
        return attributes_
                   ? std::span<const std::optional<GeometryBounds>>{attributes_->skin_joint_bounds_}
                   : std::span<const std::optional<GeometryBounds>>{};
    }

    /**
     * @brief Borrow the geometry's relative target data in weight order.
     */
    [[nodiscard]] std::span<const MorphTarget> MorphTargets() const noexcept {
        return attributes_ ? std::span<const MorphTarget>{attributes_->morph_targets_}
                           : std::span<const MorphTarget>{};
    }

    /**
     * @brief Read the sum of weights whose RGB targets were authored as absolute values.
     * @param weights Resolved coefficients in geometry target order.
     * @return The absolute color weight subtracted from the tinted base contribution.
     */
    [[nodiscard]] double SumAbsoluteMorphColorWeights(
        std::span<const float> weights) const noexcept;

    /**
     * @brief Borrow the current vertex array until the next successful geometry edit.
     */
    [[nodiscard]] std::span<const Vertex> Vertices() const noexcept {
        return attributes_ ? std::span<const Vertex>{attributes_->vertices_}
                           : std::span<const Vertex>{};
    }

    /**
     * @brief Borrow GPU draw indices, including the implicit closing index of a line loop.
     * @return Empty span when the geometry uses the vertex order directly.
     */
    [[nodiscard]] std::span<const std::uint32_t> Indices() const noexcept {
        return attributes_ ? std::span<const std::uint32_t>{attributes_->indices_}
                           : std::span<const std::uint32_t>{};
    }

    /**
     * @brief Create a box centered at the origin with one UV rectangle per face.
     * @param width Full extent along X.
     * @param height Full extent along Y.
     * @param depth Full extent along Z.
     * @return Shared triangle list for a centered box.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry>
    Box(float width = 1.0f, float height = 1.0f, float depth = 1.0f);

    /**
     * @brief Create a centered XY rectangle with the front facing local +Z.
     * @param width Positive full width along X.
     * @param height Positive full height along Y.
     * @return Indexed triangles with top-down UVs, ready to share with a mesh or Reflector.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Plane(float width = 1, float height = 1);

    /**
     * @brief Create an indexed sphere centered at the origin, with analytic normals and top-down
     * UVs.
     * @param radius Positive distance from the center to the surface.
     * @param widthSegments Number of segments around the equator, at least three.
     * @param heightSegments Number of segments from pole to pole, at least two.
     * @return Sphere geometry ready to share across materials and meshes.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry>
    Sphere(float radius = 1.0f, unsigned widthSegments = 32, unsigned heightSegments = 16);

    /**
     * @brief Sweep a round tube along a torus knot centered at the origin.
     * @param radius Positive radius of the torus curve.
     * @param tubeRadius Positive radius of the swept cross section.
     * @param tubularSegments Number of closed segments along the curve, at least three.
     * @param radialSegments Number of segments around each tube section, at least three.
     * @param p Positive winding count around the torus axis.
     * @param q Positive winding count around the torus cross section.
     * @return Shared indexed geometry with outward normals and top-down UVs.
     * @throws std::invalid_argument If a dimension, winding count or segment count is invalid.
     * @throws std::length_error If the tessellation exceeds the indexed draw range.
     * @details Coprime winding counts traverse the curve once. For example,
     * `Geometry::TorusKnot(1.5f, 0.5f, 200, 16)` creates the stock (2, 3) knot.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> TorusKnot(
        float    radius          = 1.0f,
        float    tubeRadius      = 0.4f,
        unsigned tubularSegments = 64,
        unsigned radialSegments  = 8,
        unsigned p               = 2,
        unsigned q               = 3);

    /**
     * @brief Create a segmented box with the usual six material groups.
     * @param width Full extent along X.
     * @param height Full extent along Y.
     * @param depth Full extent along Z.
     * @param widthSegments Number of subdivisions along X.
     * @param heightSegments Number of subdivisions along Y.
     * @param depthSegments Number of subdivisions along Z.
     * @return Indexed geometry with independent UVs on each face.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Box(
        float    width,
        float    height,
        float    depth,
        unsigned widthSegments,
        unsigned heightSegments = 1,
        unsigned depthSegments  = 1);

    /**
     * @brief Create a segmented XY plane facing local +Z.
     * @param width Full extent along X.
     * @param height Full extent along Y.
     * @param widthSegments Number of cells along X.
     * @param heightSegments Number of cells along Y.
     * @return Indexed quad grid with top-down UVs.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry>
    Plane(float width, float height, unsigned widthSegments, unsigned heightSegments = 1);

    /**
     * @brief Create a full or partial sphere with angular clipping.
     * @param radius Positive sphere radius.
     * @param widthSegments Number of azimuth segments.
     * @param heightSegments Number of polar segments.
     * @param phiStart Starting azimuth in radians.
     * @param phiLength Azimuth sweep in radians, up to one turn.
     * @param thetaStart Starting polar angle from local +Y.
     * @param thetaLength Polar sweep in radians, clamped to the south pole.
     * @return Indexed spherical surface with analytic unit normals.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Sphere(
        float    radius,
        unsigned widthSegments,
        unsigned heightSegments,
        double   phiStart,
        double   phiLength   = 2 * std::numbers::pi,
        double   thetaStart  = 0,
        double   thetaLength = std::numbers::pi);

    /**
     * @brief Create a flat circular sector facing local +Z.
     * @param radius Positive outer radius.
     * @param segments Number of wedges, at least three.
     * @param start First angle from local +X, in radians.
     * @param length Counterclockwise sweep in radians, up to one turn.
     * @return Indexed geometry with planar UVs.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Circle(
        float    radius   = 1,
        unsigned segments = 32,
        double   start    = 0,
        double   length   = 2 * std::numbers::pi);

    /**
     * @brief Create a flat annular sector facing local +Z.
     * @param innerRadius Nonnegative inner radius.
     * @param outerRadius Outer radius greater than innerRadius.
     * @param thetaSegments Number of angular cells, at least three.
     * @param phiSegments Number of radial cells, at least one.
     * @param start First angle from local +X, in radians.
     * @param length Counterclockwise sweep in radians, up to one turn.
     * @return Indexed geometry with planar UVs.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Ring(
        float    innerRadius   = 0.5f,
        float    outerRadius   = 1,
        unsigned thetaSegments = 32,
        unsigned phiSegments   = 1,
        double   start         = 0,
        double   length        = 2 * std::numbers::pi);

    /**
     * @brief Create a full or partial cylinder or tapered frustum about local Y.
     * @param radiusTop Nonnegative upper radius.
     * @param radiusBottom Nonnegative lower radius. At least one radius must be positive.
     * @param height Positive full height along Y.
     * @param radialSegments Number of angular segments, at least three.
     * @param heightSegments Number of vertical cells.
     * @param openEnded Omit both caps when true.
     * @param start Initial angle around Y in radians.
     * @param length Sweep in radians, up to one turn.
     * @return Indexed mesh with material slots 0 for sides, 1 for top and 2 for bottom.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Cylinder(
        float    radiusTop      = 1,
        float    radiusBottom   = 1,
        float    height         = 1,
        unsigned radialSegments = 32,
        unsigned heightSegments = 1,
        bool     openEnded      = false,
        double   start          = 0,
        double   length         = 2 * std::numbers::pi);

    /**
     * @brief Create a cone by closing the upper radius of a cylinder.
     * @param radius Positive base radius.
     * @param height Positive total height along Y.
     * @param radialSegments Number of angular segments.
     * @param heightSegments Number of vertical cells.
     * @param openEnded Omit the base when true.
     * @param start Initial angle around Y in radians.
     * @param length Sweep in radians, up to one turn.
     * @return Indexed mesh with cylinder-compatible material groups.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Cone(
        float    radius         = 1,
        float    height         = 1,
        unsigned radialSegments = 32,
        unsigned heightSegments = 1,
        bool     openEnded      = false,
        double   start          = 0,
        double   length         = 2 * std::numbers::pi);

    /**
     * @brief Create a cylinder with hemisphere ends along local Y.
     * @param radius Positive common radius of the ends and cylinder.
     * @param height Length of the straight section between the hemisphere centers.
     * @param capSegments Number of latitude cells on each hemisphere.
     * @param radialSegments Number of angular segments, at least three.
     * @param heightSegments Number of cells along the straight section.
     * @return Indexed mesh with smooth normals across both joins.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Capsule(
        float    radius         = 1,
        float    height         = 1,
        unsigned capSegments    = 4,
        unsigned radialSegments = 8,
        unsigned heightSegments = 1);

    /**
     * @brief Revolve a bottom-to-top radius/height profile about Y.
     * @param profile Two or more points with a nonnegative X radius and local Y height.
     * @param segments Number of angular segments, at least three.
     * @param start Initial angle around Y in radians.
     * @param length Sweep in radians, up to one turn.
     * @return Indexed surface with smoothed profile normals and top-down UVs.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Lathe(
        std::span<const Vec2> profile,
        unsigned              segments = 12,
        double                start    = 0,
        double                length   = 2 * std::numbers::pi);

    /**
     * @brief Create the default three-point spindle profile.
     * @return Revolved surface with twelve angular segments.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Lathe();

    /**
     * @brief Sweep a round cross section around a circle in the XY plane.
     * @param radius Positive distance to the center of the cross section.
     * @param tubeRadius Positive cross-section radius.
     * @param radialSegments Number of segments around the tube.
     * @param tubularSegments Number of segments around the torus arc.
     * @param arc Sweep from local +X in radians, up to one turn.
     * @param thetaStart First cross-section angle in radians.
     * @param thetaLength Angular extent of the cross section in radians.
     * @return Indexed surface with outward normals and independent UV seams.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Torus(
        float    radius          = 1,
        float    tubeRadius      = 0.4f,
        unsigned radialSegments  = 12,
        unsigned tubularSegments = 48,
        double   arc             = 2 * std::numbers::pi,
        double   thetaStart      = 0,
        double   thetaLength     = 2 * std::numbers::pi);

    /**
     * @brief Subdivide a polyhedron and project its vertices to the given radius.
     * @param vertices Polyhedron corners with nonzero directions from the origin.
     * @param indices Complete outward-facing triangles in the input vertex order.
     * @param radius Positive distance to the projected surface.
     * @param detail Number of subdivisions per edge minus one.
     * @return Geometry with flat normals at detail zero and radial normals above zero.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Polyhedron(
        std::span<const Vec3>          vertices,
        std::span<const std::uint32_t> indices,
        float                          radius = 1,
        unsigned                       detail = 0);

    /**
     * @brief Create a tetrahedron centered at the origin.
     * @param radius Positive vertex radius.
     * @param detail Optional projected subdivisions.
     * @return Triangles with spherical UVs and outward normals.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Tetrahedron(
        float    radius = 1,
        unsigned detail = 0);

    /**
     * @brief Create an octahedron centered at the origin.
     * @param radius Positive vertex radius.
     * @param detail Optional projected subdivisions.
     * @return Triangles with spherical UVs and outward normals.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Octahedron(
        float    radius = 1,
        unsigned detail = 0);

    /**
     * @brief Create an icosahedron centered at the origin.
     * @param radius Positive vertex radius.
     * @param detail Optional projected subdivisions.
     * @return Triangles with spherical UVs and outward normals.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Icosahedron(
        float    radius = 1,
        unsigned detail = 0);

    /**
     * @brief Create a dodecahedron centered at the origin.
     * @param radius Positive vertex radius.
     * @param detail Optional projected subdivisions of the triangular faces.
     * @return Triangles with spherical UVs and outward normals.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Dodecahedron(
        float    radius = 1,
        unsigned detail = 0);

    /**
     * @brief Sweep a circular cross section along a spatial curve.
     * @param path Callback returning a position at normalized arc length in [0, 1].
     * @param tubularSegments Number of spans along the path.
     * @param radius Positive tube radius.
     * @param radialSegments Number of cells around each cross section.
     * @param closed Join the last section to the first and distribute the seam twist.
     * @return Indexed tube with top-down UVs.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Tube(
        const std::function<Vec3(double)>& path,
        unsigned                           tubularSegments = 64,
        float                              radius          = 1,
        unsigned                           radialSegments  = 8,
        bool                               closed          = false);

    /**
     * @brief Sweep the default quadratic path from (-1, -1, 0) to (1, 1, 0).
     * @return Round indexed geometry with the default tube radius and subdivisions.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Tube();

    /**
     * @brief Fill an XY contour with optional holes and a +Z normal.
     * @param contour Outer polygon. Closing repetition of the first point is optional.
     * @param holes Interior contours. Either winding is accepted for every contour.
     * @return Indexed triangles with world-local planar UVs.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Shape(
        std::span<const Vec2>              contour,
        std::span<const std::vector<Vec2>> holes = {});

    /**
     * @brief Create the default centered triangular shape.
     * @return Flat geometry facing +Z.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Shape();

    /**
     * @brief Extrude an XY contour and optional holes into a capped solid.
     * @param contour Outer polygon in local XY coordinates.
     * @param options Depth, bevel, steps and optional path.
     * @param holes Interior contours.
     * @return Geometry with material slot 0 for caps and 1 for walls.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Extrude(
        std::span<const Vec2>              contour,
        const ExtrudeOptions&              options = {},
        std::span<const std::vector<Vec2>> holes   = {});

    /**
     * @brief Extrude the default centered square with one unit of depth and rounded bevels.
     * @return Capped solid with independently assignable face and wall materials.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Extrude();

    /**
     * @brief Extract geometric triangle edges as one-pixel line segments.
     * @param geometry Source triangle geometry.
     * @param thresholdAngle Minimum angle between adjacent face normals, in degrees.
     * @return Line geometry containing boundary edges and sufficiently sharp creases.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Edges(
        const Geometry& geometry,
        float           thresholdAngle = 1);

    /**
     * @brief Extract the unique triangle edges including triangulation diagonals.
     * @param geometry Source triangle geometry.
     * @return Line geometry suitable for constructing a Line scene node.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Wireframe(const Geometry& geometry);

    /**
     * @brief Optional application data. Starts empty and is ignored by the renderer.
     * @details Assign through a shared const handle. Read with std::any_cast<T>(&user_data_).
     */
    mutable std::any user_data_{};

private:

    friend class Mesh;
    friend class Detail::Compositor;
    friend class Detail::MeshTopology;

    /**
     * @brief Read the edit generation of shared geometry used to invalidate accumulated frames.
     * @return Generation advanced only after a new attribute version is successfully published.
     */
    [[nodiscard]] static std::uint64_t EditGeneration() noexcept;

    /**
     * @brief Distinguish an internal render header from an editable application geometry.
     */
    enum class HeaderKind {
        SNAPSHOT
    };

    /**
     * @brief Construct a render header without allocating editable vertex storage.
     * @param kind Select the internal header constructor.
     */
    explicit Geometry(HeaderKind kind) noexcept;

    /**
     * @brief Prepare the lightweight draw header before any renderer can read the geometry.
     */
    void PrepareRenderSnapshot() const;

    /**
     * @brief Reject edits to fixed draw snapshots and non-vertex primitive streams.
     */
    void RequireEditableVertices() const;

    /**
     * @brief Replace one finite vector-valued base stream and preserve the other attributes.
     * @param values Vectors in vertex order.
     * @param attribute Vertex member receiving the new stream.
     */
    void SetVectorAttribute(std::span<const Vec3> values, Vec3 Vertex::* attribute) const;

    /**
     * @brief Reject nonfinite data before publishing or rebasing its morph streams.
     * @param vertices Base attributes being validated.
     */
    static void ValidateVertexAttributes(std::span<const Vertex> vertices);

    /**
     * @brief Publish validated attributes, leaving existing draw packets on their old version.
     * @param replacement Complete vertex data and its recalculated bounds.
     */
    void PublishAttributes(const Geometry& replacement) const noexcept;

    /**
     * @brief Rebuild one complete vertex version while preserving absolute morph endpoints.
     * @param vertices Replacement base vertices in their original order.
     * @param indices Authored index order with no generated line-loop closure.
     * @param secondaryUvs Optional alternate UVs in vertex order.
     * @param first Beginning of any base-attribute change that needs to rebase absolute targets.
     * @param count Number of changed base vertices, or zero for UV and index edits.
     * @param colors Optional replacement stream borrowed during construction.
     * @return Complete geometry with validated connectivity and bounds.
     */
    [[nodiscard]] std::shared_ptr<const Geometry> BuildVertexRevision(
        std::vector<Vertex>&&                 vertices,
        std::vector<std::uint32_t>&&          indices,
        std::vector<SecondaryUv>&&            secondaryUvs,
        std::size_t                           first,
        std::size_t                           count,
        std::optional<std::span<const Color>> colors = std::nullopt) const;

    /**
     * @brief Copy the source indices before any backend-specific line-loop closure was added.
     * @return Index order suitable for geometry construction.
     */
    [[nodiscard]] std::vector<std::uint32_t> CopyAuthoredIndices() const;

    /**
     * @brief Create an independent triangle snapshot with updated base attributes.
     * @param vertices Replacement span with the same attribute layout.
     * @param first First vertex to replace without changing the index or group order.
     * @return Snapshot carrying the existing animation streams and recalculated bounds.
     */
    [[nodiscard]] std::shared_ptr<const Geometry> WithVertices(
        std::span<const Vertex> vertices,
        std::size_t             first) const;

    /**
     * @brief Convert a validated target's absolute streams to the common relative GPU format.
     * @param target Target belonging to this geometry, with counts already validated.
     * @throws std::invalid_argument If conversion yields a nonfinite displacement.
     */
    void NormalizeAbsoluteMorph(MorphTarget& target);

    /**
     * @brief Mutable submission metadata shared by owners of the immutable vertex streams.
     */
    mutable Detail::DrawRangeState draw_range_;

    /**
     * @brief Material-only ranges, independent of immutable uploaded attributes and indices.
     */
    mutable std::vector<GeometryGroup> groups_;

    /**
     * @brief Immutable connectivity shared by the renderer and scene graph.
     */
    PrimitiveTopology topology_{PrimitiveTopology::TRIANGLES};

    /**
     * @brief Current editable attributes. Recorded geometry owns the version it captured.
     */
    mutable std::shared_ptr<Detail::GeometryAttributes> attributes_;

    /**
     * @brief Private edit buffer kept separate from active draws until MarkNeedsUpdate.
     */
    mutable std::optional<std::vector<Vertex>> staged_vertices_;

    /**
     * @brief GPU identity shared by all draws until these attributes change.
     */
    mutable std::shared_ptr<const Geometry> render_snapshot_;

    /**
     * @brief Distinguish a submitted geometry from the editable source that published it.
     */
    bool frozen_{};

    /**
     * @brief Stable instance data for point geometry, empty for triangles.
     */
    std::vector<PointVertex> points_;

    /**
     * @brief Immutable point bounds with children in authored order at indices 2i+1 and 2i+2.
     */
    std::vector<GeometryBounds> point_bounds_tree_;

    /**
     * @brief Optional UV stream appended to the immutable point buffer at upload.
     */
    std::vector<Vec2> point_uvs_;

    /**
     * @brief Instance records used only by wide-line draws.
     */
    std::vector<LineSegment> wide_segments_;

    /**
     * @brief Optional subdivisions of the shared endpoint buffer in submission order.
     */
    std::vector<GeometryBounds> wide_line_page_bounds_;

    /**
     * @brief Packed, visible Gaussian instances for the receiving View.
     */
    std::vector<ProjectedGaussian> gaussians_;

    /**
     * @brief Local axes with at least one nonconstant wide line segment.
     */
    unsigned wide_line_varying_axes_{};

    /**
     * @brief Cached at construction so independent strokes skip adjacency work at draw time.
     */
    bool wide_line_has_joins_{};

    /**
     * @brief Midpoint of non-triangle bounds used for transparent sorting.
     */
    mutable Vec3 primitive_center_;

    /**
     * @brief Local extent computed once at geometry creation for camera culling.
     */
    mutable std::optional<GeometryBounds> bounds_;
};

}  // namespace XOS::Nerion
#endif
