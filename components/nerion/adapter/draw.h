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

#include <glm/vec4.hpp>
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
     * @brief Check whether this draw uses the triangle mesh's derived edge indices.
     * @return True only for mesh-material wireframe on triangle geometry.
     */
    [[nodiscard]] bool Wireframe() const noexcept {
        return material_.wireframe_ && geometry_->Topology() == PrimitiveTopology::TRIANGLES;
    }

    /**
     * @brief Resolve native connectivity without changing the underlying geometry.
     * @return Line segments for wireframe, or the source topology for every other draw.
     */
    [[nodiscard]] PrimitiveTopology Topology() const noexcept {
        return Wireframe() ? PrimitiveTopology::LINE_SEGMENTS : geometry_->Topology();
    }
};

}  // namespace XOS::Nerion::Detail
#endif
