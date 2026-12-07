/**
 * @file geometry.h
 * @brief Shared immutable triangle or point geometry with per-device GPU buffer reuse.
 */

#ifndef NXR_SCENE_GEOMETRY_H
#define NXR_SCENE_GEOMETRY_H

#include "../core/color.h"
#include "../renderable/point-vertex.h"
#include "../renderable/line-segment.h"
#include "../renderable/projected-gaussian.h"
#include "vertex.h"
#include "skin-vertex.h"
#include "morph-target.h"
#include "primitive-topology.h"
#include "geometry-bounds.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Share geometry among Mesh or Points instances to reuse the same GPU allocation.
 */
class Geometry final {
public:

    /**
     * @brief Optional TEXCOORD_1 through TEXCOORD_3 for one vertex.
     */
    using SecondaryUv = std::array<Vec2, 3>;

    /**
     * @brief Get the source connectivity used to construct this geometry.
     * @return Immutable topology shared by all instances.
     */
    [[nodiscard]] PrimitiveTopology Topology() const noexcept {
        return topology_;
    }

    /**
     * @brief Borrow the finite bounds of immutable triangle positions or wide-line endpoints.
     * @return Local bounds when available for this geometry.
     */
    [[nodiscard]] const std::optional<GeometryBounds>& LocalBounds() const noexcept {
        return bounds_;
    }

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
     * @brief Take ownership of base point data and its relative morph deltas.
     * @param points Interleaved positions and colors shared across instances.
     * @param pointUvs Optional top-down texture coordinates in point order.
     * @param morphTargets Named position and color deltas in weight order.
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
     * @param morphTargets Relative deformations in the model's target order.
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
     * @param morphTargets Relative targets sharing the vertex order.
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
        return secondary_uvs_;
    }

    /**
     * @brief Borrow immutable linear RGBA multipliers for base color and coverage.
     * @return Empty span when all vertices use white.
     */
    [[nodiscard]] std::span<const Color> Colors() const noexcept {
        return colors_;
    }

    /**
     * @brief Borrow the joint attribute stream, which is empty for rigid geometry.
     */
    [[nodiscard]] std::span<const SkinVertex> SkinVertices() const noexcept {
        return skin_;
    }

    /**
     * @brief Borrow the geometry's relative target data in weight order.
     */
    [[nodiscard]] std::span<const MorphTarget> MorphTargets() const noexcept {
        return morph_targets_;
    }

    /**
     * @brief Borrow the vertex array for the lifetime of this geometry.
     */
    [[nodiscard]] std::span<const Vertex> Vertices() const noexcept {
        return vertices_;
    }

    /**
     * @brief Borrow GPU draw indices, including the implicit closing index of a line loop.
     * @return Empty span when the geometry uses the vertex order directly.
     */
    [[nodiscard]] std::span<const std::uint32_t> Indices() const noexcept {
        return indices_;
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

private:

    /**
     * @brief Immutable connectivity shared by the renderer and scene graph.
     */
    PrimitiveTopology topology_{PrimitiveTopology::TRIANGLES};

    /**
     * @brief Stable storage retained for upload or device recreation.
     */
    std::vector<Vertex> vertices_;

    /**
     * @brief Optional GPU-ready draw order.
     */
    std::vector<std::uint32_t> indices_;

    /**
     * @brief Optional joint influences uploaded once with the other immutable attributes.
     */
    std::vector<SkinVertex> skin_;

    /**
     * @brief Shared deltas uploaded once per geometry and graphics device.
     */
    std::vector<MorphTarget> morph_targets_;

    /**
     * @brief Optional auxiliary UVs that leave the primary vertex stride unchanged.
     */
    std::vector<SecondaryUv> secondary_uvs_;

    /**
     * @brief Optional vertex colors stored separately to retain the primary vertex stride.
     */
    std::vector<Color> colors_;

    /**
     * @brief Stable instance data for point geometry, empty for triangles.
     */
    std::vector<PointVertex> points_;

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

    /** @brief Local axes with at least one nonconstant wide line segment. */
    unsigned wide_line_varying_axes_{};

    /**
     * @brief Cached at construction so independent strokes skip adjacency work at draw time.
     */
    bool wide_line_has_joins_{};

    /**
     * @brief Midpoint of non-triangle bounds used for transparent sorting.
     */
    Vec3 primitive_center_;

    /**
     * @brief Local extent computed once at geometry creation for camera culling.
     */
    std::optional<GeometryBounds> bounds_;
};

}  // namespace XOS::Nerion
#endif
