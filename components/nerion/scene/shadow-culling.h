/**
 * @file shadow-culling.h
 * @brief Build conservative caster masks for the faces of a shadow atlas.
 */

#ifndef NXR_SCENE_SHADOW_CULLING_H
#define NXR_SCENE_SHADOW_CULLING_H

#include "../adapter/draw.h"
#include "../adapter/shadow-plan.h"

#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Determine which light faces each eligible camera packet can enter.
 * @param draws Draw packets after camera ordering, before any camera override replaces them.
 * @param plan Shadow atlas with finalized tile size and light-space transforms.
 * @return Masks indexed by the input draw. An empty vector keeps the original full submission.
 */
[[nodiscard]] std::vector<ShadowPlan::FaceMask> BuildShadowFaceMasks(
    std::span<const Draw> draws,
    const ShadowPlan&     plan);

}  // namespace XOS::Nerion::Detail
#endif
