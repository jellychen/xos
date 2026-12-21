/**
 * @file line.h
 * @brief Scene node for native one-pixel line geometry.
 */

#ifndef NXR_RENDER_RENDERABLE_LINE_H
#define NXR_RENDER_RENDERABLE_LINE_H

#include "../scene/geometry.h"
#include "../scene/material/basic.h"
#include "../scene/morph-weights.h"
#include "../scene/object-3d.h"

#include <optional>
#include <string_view>

namespace XOS::Nerion {

/**
 * @brief Unlit line tint, opacity, optional map and alpha settings.
 */
using LineBasicMaterial = MeshBasicMaterial;

/**
 * @brief Add a one-pixel line to a Scene using a shared line geometry and an unlit material.
 * @details Use PrimitiveTopology::LINE_SEGMENTS, LINE_STRIP or LINE_LOOP when creating the
 * geometry. Edit material or morph influences between rendering submissions.
 */
class Line : public Object3D {
public:

    /**
     * @brief Instantiate line geometry with a copy of the material.
     * @param geometry Shared immutable line geometry.
     * @param material Unlit tint, UV map and alpha settings.
     * @throws std::invalid_argument If geometry is null or has non-line topology.
     */
    explicit Line(std::shared_ptr<const Geometry> geometry, const LineBasicMaterial& material = {});

    /**
     * @brief Replace the line streams while preserving the node and material.
     * @param geometry New segments, strip or loop. New morph influences start at zero.
     * @throws std::invalid_argument If the replacement is null or has a non-line topology.
     */
    void SetGeometry(const std::shared_ptr<const Geometry>& geometry);

    /**
     * @brief Borrow the immutable geometry owner for the lifetime of this line.
     * @return Geometry shared across node instances.
     */
    [[nodiscard]] const std::shared_ptr<const Geometry>& GetGeometry() const noexcept {
        return geometry_;
    }

    /**
     * @brief Look up the weight index for an authored morph target name.
     * @param name Case-sensitive target name.
     * @return Zero-based index, or no index when the geometry lacks the target.
     */
    [[nodiscard]] std::optional<std::size_t> GetMorphTargetIndex(
        std::string_view name) const noexcept;

    /**
     * @brief Edit one position morph weight for the next submission.
     * @param target Index obtained from GetMorphTargetIndex or the geometry target order.
     * @param weight Finite relative influence, where values outside [0, 1] extrapolate.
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
     * @brief Borrow animation state, which is empty on static geometry.
     * @return Shared owner valid until this node changes its weight binding.
     */
    [[nodiscard]] const std::shared_ptr<MorphWeights>& GetMorphWeights() const noexcept {
        return morph_weights_;
    }

    /**
     * @brief Bind per-node weights shared with sibling primitives of one glTF node.
     * @param weights Nonempty state with one weight per geometry target in matching order.
     */
    void SetMorphWeights(const std::shared_ptr<MorphWeights>& weights);

    /**
     * @brief Unlit controls copied into each draw packet.
     */
    LineBasicMaterial material_;

    /**
     * @brief Whether a passing fragment updates depth. Blended glTF lines disable writes.
     */
    bool depth_write_{true};

private:

    /**
     * @brief Shared vertex data and native line connectivity.
     */
    std::shared_ptr<const Geometry> geometry_;

    /**
     * @brief Per-node influence state, present only when the geometry contains targets.
     */
    std::shared_ptr<MorphWeights> morph_weights_;
};

}  // namespace XOS::Nerion
#endif
