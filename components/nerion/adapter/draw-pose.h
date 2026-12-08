/**
 * @file draw-pose.h
 * @brief Immutable skin and morph data shared by the draw packets of a scene mesh.
 */

#ifndef NXR_ADAPTER_DRAW_POSE_H
#define NXR_ADAPTER_DRAW_POSE_H

#include "../core/matrix.h"

#include <glm/vec4.hpp>

#include <memory>
#include <span>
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
     * @brief Retain the original palette when only the morph influences differ.
     * @details The owner holds the matrices directly so borrowing never follows a chain.
     */
    std::shared_ptr<const DrawPose> palette_owner_{};

    /**
     * @brief Borrow local joint matrices and their stable identity for this submission.
     * @return Contiguous matrices kept alive by this snapshot, empty for a rigid pose.
     */
    [[nodiscard]] std::span<const Matrix> Palette() const noexcept {
        return palette_owner_ ? std::span{palette_owner_->palette_} : std::span{palette_};
    }

    /**
     * @brief Transfer pose storage or keep the rigid path allocation-free.
     * @param palette Joint matrices, empty for a mesh with no skin.
     * @param morph Active morphs, empty when no target contributes.
     * @param vertexTint Whether morph begins with the instance RGB adjustment.
     * @return Pose identity shared by all packets using this geometry and snapshot.
     */
    [[nodiscard]] static std::shared_ptr<const DrawPose>
    Make(std::vector<Matrix>&& palette, std::vector<glm::uvec4>&& morph, bool vertexTint = false) {
        if (palette.empty() && morph.empty()) {
            return {};
        }
        return std::make_shared<const DrawPose>(std::move(palette), std::move(morph), vertexTint);
    }

    /**
     * @brief Replace per-placement morphs without copying the inherited joint matrices.
     * @param base Original mesh pose, or an empty pointer when the mesh has no deformation.
     * @param morph Influences selected for this placement, including an empty override.
     * @param vertexTint Whether the first influence adjusts instance RGB.
     * @return Snapshot with the shared palette and the new influences, or no rigid snapshot.
     */
    [[nodiscard]] static std::shared_ptr<const DrawPose> WithMorph(
        const std::shared_ptr<const DrawPose>& base,
        std::vector<glm::uvec4>&&              morph,
        bool                                   vertexTint) {
        if (!base || base->Palette().empty()) {
            return Make({}, std::move(morph), vertexTint);
        }
        return std::make_shared<const DrawPose>(
            std::vector<Matrix>{},
            std::move(morph),
            vertexTint,
            base->palette_owner_ ? base->palette_owner_ : base);
    }
};

}  // namespace XOS::Nerion::Detail
#endif
