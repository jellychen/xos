/**
 * @file forward-ggx.h
 * @brief Immutable split-sum coefficients for real-time GGX closures.
 */

#ifndef NXR_RENDER_SCENE_IBL_FORWARD_GGX_H
#define NXR_RENDER_SCENE_IBL_FORWARD_GGX_H

#include <array>
#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Return the process-lifetime binary16 pairs used by the forward material shaders.
 * @details The 32-square scale/bias and edge tint grids occupy 1024 and 512 words.
 * The remaining 2048 words hold a 16-cubed transmission grid with optical coordinate
 * first, followed by view angle and roughness. The full data fits beside the legacy
 * 256-word texture in one portable 16 KiB uniform block.
 * @return A borrowed immutable block with the first value in each low half.
 */
[[nodiscard]] const std::array<std::uint32_t, 3584>& ForwardGgx() noexcept;

}  // namespace XOS::Nerion::Detail

#endif
