/**
 * @file prune-indirect-draws.h
 * @brief Remove opaque camera packets after capturing world-space emissive geometry.
 */

#ifndef NXR_RENDER_COMPOSITOR_PRUNE_INDIRECT_DRAWS_H
#define NXR_RENDER_COMPOSITOR_PRUNE_INDIRECT_DRAWS_H

#include "../adapter/draw.h"
#include "../adapter/shadow-plan.h"
#include "../scene/camera/frustum.h"

#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Compact an opaque scene range while retaining light-space casters.
 * @param draws Frame draw storage, ending with the current scene and its standalone casters.
 * @param first Absolute offset of the current scene.
 * @param opaqueEnd Exclusive end of the current scene's opaque prefix.
 * @param frustum Centered camera volume padded for the smallest raster sample.
 * @param shadows Current scene's mutable shadow indices, or null if it has no atlas.
 * @pre World-space emitters and blockers have already been packed. No draw passes for this scene
 * have been published, so later camera boundaries can be adjusted by the returned count.
 * @return Number of packets removed from the camera range, including those retained for shadows.
 */
[[nodiscard]] std::size_t PruneIndirectDraws(
    std::vector<Draw>&   draws,
    std::size_t          first,
    std::size_t          opaqueEnd,
    const CameraFrustum& frustum,
    ShadowPlan*          shadows);

}  // namespace XOS::Nerion::Detail
#endif
