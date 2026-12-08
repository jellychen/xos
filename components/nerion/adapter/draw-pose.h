/**
 * @file draw-pose.h
 * @brief Immutable skin and morph data shared by the draw packets of a scene mesh.
 */

#ifndef NXR_ADAPTER_DRAW_POSE_H
#define NXR_ADAPTER_DRAW_POSE_H

#include "../core/matrix.h"

#include <glm/vec4.hpp>

#include <memory>
#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Retain one pose for submissions referencing the same immutable geometry.
 */
struct DrawPose {
    /**
     * @brief Animated joint matrices in mesh-local space.
     */
    std::vector<Matrix> palette_;

    /**
     * @brief Active morph influences addressed by original vertex indices.
     */
    std::vector<glm::uvec4> morph_;

    /**
     * @brief Whether the leading morph record applies this placement's RGB at the vertex.
     */
    bool vertex_tint_{};

    /**
     * @brief Transfer pose storage or keep the rigid path allocation-free.
     * @param palette Joint matrices, empty for a mesh with no skin.
     * @param morph Active morphs, empty when no target contributes.
     * @param vertexTint Whether morph begins with the instance RGB adjustment.
     * @return Pose identity shared by all packets using this geometry and snapshot.
     */
    [[nodiscard]] static std::shared_ptr<const DrawPose> Make(
        std::vector<Matrix>&& palette, std::vector<glm::uvec4>&& morph, bool vertexTint = false) {
        if (palette.empty() && morph.empty()) {
            return {};
        }
        return std::make_shared<const DrawPose>(std::move(palette), std::move(morph), vertexTint);
    }
};

}  // namespace XOS::Nerion::Detail
#endif
