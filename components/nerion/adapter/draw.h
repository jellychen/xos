/**
 * @file draw.h
 * @brief Immutable submission packet for a scene primitive.
 */

#ifndef NXR_ADAPTER_DRAW_H
#define NXR_ADAPTER_DRAW_H

#include "../core/matrix.h"
#include "../renderable/line-material.h"
#include "../scene/geometry.h"
#include "../scene/material/surface.h"
#include "point-draw.h"
#include "raster-depth-bias.h"
#include "wide-line-range.h"

#include <glm/vec4.hpp>

#include <cmath>
#include <cstdint>
#include <optional>

namespace XOS::Nerion {
class Object3D;
class Reflector;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Immutable submission packet for a scene primitive.
 */
struct Draw {
    /**
     * @brief Keeps the vertex source valid during encoding.
     */
    std::shared_ptr<const Geometry> geometry_;

    /**
     * @brief Texture and tint for this draw.
     */
    MeshMaterial material_;

    /**
     * @brief Local-to-output-clip transform.
     */
    Matrix transform_;

    /**
     * @brief Local-to-world transform for light evaluation and tangent-space normals.
     */
    Matrix model_;

    /**
     * @brief Animated joint matrices expressed in mesh-local space.
     */
    std::vector<Matrix> palette_;

    /**
     * @brief Active per-instance influences. The same snapshot drives color and shadow draws.
     */
    std::vector<glm::uvec4> morph_;

    /**
     * @brief Whether this mesh contributes depth to the view's shadow atlas.
     */
    bool cast_shadow_{};

    /**
     * @brief Whether this mesh evaluates the view's shadow atlas in its lighting shader.
     */
    bool receive_shadow_{};

    /**
     * @brief Additional raster controls for geometry containing point instances.
     */
    PointDraw points_{};

    /**
     * @brief Depth-write policy when geometry uses native line topology.
     */
    bool line_depth_write_{true};

    /**
     * @brief Width, dash pattern and endpoint color policy for wide-line geometry.
     */
    LineMaterial wide_line_{};

    /**
     * @brief Ordered surviving instance ranges. Empty selects the complete wide-line buffer.
     */
    std::vector<WideLineRange> wide_line_ranges_;

    /**
     * @brief Mesh identity borrowed during frame planning to match outline selections.
     */
    const Object3D* object_{};

    /**
     * @brief Nonzero recording-local identity of an InstancedMesh draw range.
     */
    std::size_t instance_group_{};

    /**
     * @brief The world-space emitter integral already accounts for this opaque source.
     */
    bool world_emitter_{};

    /**
     * @brief Mirror node borrowed by the compositor while planning its reflected scene.
     */
    const Reflector* reflector_{};

    /**
     * @brief Optional linear color attachment produced by this mesh's reflected camera.
     */
    std::optional<unsigned> reflection_{};

    /**
     * @brief Optional index of retained depth reconstruction controls for this mirror.
     */
    std::optional<unsigned> reflection_depth_{};

    /**
     * @brief Authored queue priorities captured during scene traversal.
     */
    float group_order_{};
    float render_order_{};

    /**
     * @brief Eye-space distance of the primitive center, cached before ordering.
     */
    float sort_depth_{};

    /**
     * @brief Stable object creation identifier used at equivalent depths and priorities.
     */
    std::uint64_t sort_id_{};

    /**
     * @brief Encode surviving wide lines without changing the source order or allocation.
     * @param submit Receives the first instance and the count of each contiguous range.
     */
    template <typename Submit>
    void ForEachWideLineRange(const Submit& submit) const {
        if (wide_line_ranges_.empty()) {
            submit(0u, static_cast<std::uint32_t>(geometry_->WideLineSegments().size()));
            return;
        }
        // The compositor has already removed empty ranges and merged adjacent ones.
        for (const auto& range : wide_line_ranges_) {
            submit(range.first_, range.count_);
        }
    }

    /**
     * @brief Resolve whether the draw updates the camera depth buffer.
     * @return False whenever depth testing is disabled, otherwise the primitive's write policy.
     */
    [[nodiscard]] bool DepthWrite() const noexcept {
        if (!material_.depth_test_) {
            return false;
        }
        switch (geometry_->Topology()) {
        case PrimitiveTopology::TRIANGLES:
            // A depth-fading reflector traditionally contributes depth even when blended.
            return (reflection_depth_.has_value() && !material_.depth_write_override_) ||
                   material_.DepthWrite();
        case PrimitiveTopology::POINTS:
            return points_.depth_write_;
        case PrimitiveTopology::WIDE_LINES:
            return wide_line_.depth_write_;
        case PrimitiveTopology::GAUSSIAN_SPLATS:
            // A translucent ellipse tests opaque depth but never masks subsequent coverage.
            return false;
        case PrimitiveTopology::LINE_SEGMENTS:
        case PrimitiveTopology::LINE_STRIP:
        case PrimitiveTopology::LINE_LOOP:
            return material_.depth_write_override_.value_or(line_depth_write_);
        }
        return false;
    }

    /**
     * @brief Check whether this draw uses the triangle mesh's derived edge indices.
     * @return True only for mesh-material wireframe on triangle geometry.
     */
    [[nodiscard]] bool Wireframe() const noexcept {
        return material_.wireframe_ && geometry_->Topology() == PrimitiveTopology::TRIANGLES;
    }

    /**
     * @brief Resolve the color pass's face policy after selecting the native topology.
     * @return The authored side for filled triangles. Point and line commands have no faces.
     */
    [[nodiscard]] MaterialSide RasterSide() const noexcept {
        return Topology() == PrimitiveTopology::TRIANGLES ? material_.Side() : MaterialSide::DOUBLE;
    }

    /**
     * @brief Check whether to submit back faces before front faces within this draw's queue slot.
     * @return True for blended, double-sided triangle surfaces using ordered face rendering.
     */
    [[nodiscard]] bool SplitsTransparentFaces() const noexcept {
        return material_.Transparent() && !material_.force_single_pass_ &&
               geometry_->Topology() == PrimitiveTopology::TRIANGLES &&
               !material_.wireframe_ && material_.Side() == MaterialSide::DOUBLE;
    }

    /**
     * @brief Check whether this surface contributes a rear layer to the transmission backdrop.
     * @return True for transmissive double-sided triangle surfaces with a filled interior.
     */
    [[nodiscard]] bool CapturesTransmissionBackface() const noexcept {
        return material_.Transmissive() && geometry_->Topology() == PrimitiveTopology::TRIANGLES &&
               !material_.wireframe_ && material_.Side() == MaterialSide::DOUBLE;
    }

    /**
     * @brief Resolve native connectivity without changing the underlying geometry.
     * @return Line segments for wireframe, or the source topology for every other draw.
     */
    [[nodiscard]] PrimitiveTopology Topology() const noexcept {
        return Wireframe() ? PrimitiveTopology::LINE_SEGMENTS : geometry_->Topology();
    }

    /**
     * @brief Resolve WebGL-style polygon offset for the native topology of this camera draw.
     * @return Finite factor and units for filled polygons, or zero bias for other draws.
     */
    [[nodiscard]] RasterDepthBias DepthBias() const noexcept {
        if (!material_.polygon_offset_ || !material_.depth_test_) {
            return {};
        }

        // Fat lines and sprites use filled quads. Native lines, wireframes, splats and points
        // keep their own raster depth, including when a backend expands points into quads.
        const auto topology = Topology();
        if (topology != PrimitiveTopology::TRIANGLES && topology != PrimitiveTopology::WIDE_LINES) {
            return {};
        }
        const auto factor = material_.polygon_offset_factor_;
        const auto units  = material_.polygon_offset_units_;
        return {std::isfinite(factor) ? factor : 0.0f, std::isfinite(units) ? units : 0.0f};
    }
};

}  // namespace XOS::Nerion::Detail
#endif
