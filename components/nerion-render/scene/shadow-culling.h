/**
 * @file shadow-culling.h
 * @brief Build conservative caster masks for the faces of a shadow atlas.
 */

#ifndef NXR_RENDER_SCENE_SHADOW_CULLING_H
#define NXR_RENDER_SCENE_SHADOW_CULLING_H

#include "../adapter/draw.h"
#include "../adapter/shadow-plan.h"

#include <optional>
#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Fit distant environment shadows to the visible receivers and nearby casters.
 * @param visible Camera packets before material override.
 * @param hidden Off-screen packets that could cast onto a visible receiver.
 * @return World center and bounding radius, or empty when no valid caster is available.
 */
[[nodiscard]] std::optional<glm::vec4> EnvironmentShadowBounds(
    std::span<const Draw> visible,
    std::span<const Draw> hidden) noexcept;

/**
 * @brief Determine which light faces each eligible camera packet can enter.
 * @param draws Draw packets after camera ordering, before any camera override replaces them.
 * @param plan Shadow atlas with finalized tile size and light-space transforms.
 * @return Masks indexed by the input draw. An empty vector keeps the original full submission.
 */
[[nodiscard]] std::vector<ShadowPlan::FaceMask> BuildShadowFaceMasks(
    std::span<const Draw> draws,
    const ShadowPlan&     plan);

/**
 * @brief Encode receiver regions that can overlap the caster depth in orthographic light faces.
 * @param draws Complete frame draw storage indexed by the final list of authored casters.
 * @param plan Atlas transforms, face membership and filters populated before this call.
 */
void PackShadowSampleBounds(std::span<const Draw> draws, ShadowPlan& plan) noexcept;

}  // namespace XOS::Nerion::Detail
#endif
