/**
 * @file draw-pose.h
 * @brief Immutable skin and morph data shared by the draw packets of a scene mesh.
 */

#ifndef NXR_RENDER_ADAPTER_DRAW_POSE_H
#define NXR_RENDER_ADAPTER_DRAW_POSE_H

#include "../core/matrix.h"
#include "../scene/geometry-bounds.h"
#include "../scene/morph-influences.h"

#include <glm/vec4.hpp>

#include <memory>
#include <optional>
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
    MorphInfluences morph_;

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
     * @brief Conservative local positional bounds captured with independent triangle Morphs.
     * @details Light-space culling still checks for skinning and material displacement.
     */
    std::optional<GeometryBounds> morph_bounds_{};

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
     * @param morphBounds Local bound for the packed positional weights, when available.
     * @return Pose identity shared by all packets using this geometry and snapshot.
     */
    [[nodiscard]] static std::shared_ptr<const DrawPose> Make(
        std::vector<Matrix>&&                palette,
        MorphInfluences&&                    morph,
        bool                                 vertexTint  = false,
        const std::optional<GeometryBounds>& morphBounds = {}) {
        if (palette.empty() && morph.empty()) {
            return {};
        }
        return std::make_shared<const DrawPose>(
            std::move(palette), std::move(morph), vertexTint, nullptr, morphBounds);
    }

    /**
     * @brief Replace per-placement morphs without copying the inherited joint matrices.
     * @param base Original mesh pose, or an empty pointer when the mesh has no deformation.
     * @param morph Influences selected for this placement, including an empty override.
     * @param vertexTint Whether the first influence adjusts instance RGB.
     * @param morphBounds Local bound for the new positional weights, when available.
     * @return Snapshot with the shared palette and the new influences, or no rigid snapshot.
     */
    [[nodiscard]] static std::shared_ptr<const DrawPose> WithMorph(
        const std::shared_ptr<const DrawPose>& base,
        MorphInfluences&&                      morph,
        bool                                   vertexTint,
        const std::optional<GeometryBounds>&   morphBounds = {}) {
        if (!base || base->Palette().empty()) {
            return Make({}, std::move(morph), vertexTint, morphBounds);
        }
        return std::make_shared<const DrawPose>(
            std::vector<Matrix>{},
            std::move(morph),
            vertexTint,
            base->palette_owner_ ? base->palette_owner_ : base,
            morphBounds);
    }
};

}  // namespace XOS::Nerion::Detail
#endif
