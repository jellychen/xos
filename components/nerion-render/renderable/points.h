/**
 * @file points.h
 * @brief Scene node that draws shared point geometry with a point sprite material.
 */

#ifndef NXR_RENDER_RENDERABLE_POINTS_H
#define NXR_RENDER_RENDERABLE_POINTS_H

#include "points-material.h"
#include "../scene/geometry.h"
#include "../scene/morph-weights.h"
#include "../scene/object-3d.h"

#include <optional>
#include <string_view>

namespace XOS::Nerion {

class Mesh;

/**
 * @brief Attach a point cloud to a Scene with Add, then edit its transform or material normally.
 * @details Set frustum_culled_ to false to submit the entire authored interval in every View.
 *          The default culling preserves source order and the full extent of each sprite.
 */
class Points final : public Object3D {
public:

    /**
     * @brief Instantiate a shared collection of point vertices.
     * @param geometry Nonempty geometry constructed from PointVertex values.
     * @param material Size and shading controls for the new instance.
     * @throws std::invalid_argument If the geometry is empty or contains triangles.
     */
    explicit Points(std::shared_ptr<const Geometry> geometry, const PointsMaterial& material = {});

    /**
     * @brief Create a point overlay that follows the source mesh's morph pose.
     * @param mesh Unskinned source. Add the points as a child to follow its transform.
     * @param material Sprite appearance and depth settings.
     * @param useVertexUvs Sample the original UVs instead of full sprite coordinates.
     * @details Captures geometry once and shares the current weights without retaining the mesh.
     */
    explicit Points(
        const Mesh&           mesh,
        const PointsMaterial& material     = {},
        bool                  useVertexUvs = false);

    /**
     * @brief Borrow the point buffer owner for reuse by another node.
     * @return Shared immutable geometry used by this object.
     */
    [[nodiscard]] const std::shared_ptr<const Geometry>& GetGeometry() const noexcept {
        return geometry_;
    }

    /**
     * @brief Look up an authored target by name before calling SetMorphWeight.
     * @param name Case-sensitive target name.
     * @return Zero-based index or an empty result when the name is absent.
     */
    [[nodiscard]] std::optional<std::size_t> GetMorphTargetIndex(
        std::string_view name) const noexcept;

    /**
     * @brief Change one instance's relative displacement before the next render.
     * @param target Zero-based index into the immutable geometry's targets.
     * @param weight Finite influence. Values outside [0, 1] extrapolate the positions.
     * @throws std::out_of_range If the target does not exist.
     * @throws std::invalid_argument If the influence is not finite.
     */
    void SetMorphWeight(std::size_t target, float weight);

    /**
     * @brief Set the first target with the supplied name, for example SetMorphWeight("Smile", 1).
     * @param name Case-sensitive channel name from the asset or authored geometry.
     * @param weight Finite influence. Negative values and extrapolation are allowed.
     * @throws std::out_of_range If no channel has this name.
     */
    void SetMorphWeight(std::string_view name, float weight);

    /**
     * @brief Borrow the instance's animation state, which is empty for static point clouds.
     * @return The shared weight owner, valid until the instance changes its binding.
     */
    [[nodiscard]] const std::shared_ptr<MorphWeights>& GetMorphWeights() const noexcept {
        return morph_weights_;
    }

    /**
     * @brief Share influences between primitives of the same animated glTF node.
     * @param weights Shared state in the same target order as this point geometry.
     * @throws std::invalid_argument If the state is absent or has the wrong number of targets.
     */
    void SetMorphWeights(const std::shared_ptr<MorphWeights>& weights);

    /**
     * @brief Material copied into the next draw packet.
     */
    PointsMaterial material_;

private:

    /**
     * @brief Shared point instances uploaded once per device.
     */
    std::shared_ptr<const Geometry> geometry_;

    /**
     * @brief Instance-local influences, shared by sibling primitives when imported.
     */
    std::shared_ptr<MorphWeights> morph_weights_;
};

}  // namespace XOS::Nerion
#endif
