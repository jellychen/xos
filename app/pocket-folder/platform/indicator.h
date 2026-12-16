/**
 * @file indicator.h
 * @brief Defines the compact disk and breathing LED artwork used across desktops.
 */

#ifndef APP_POCKET_FOLDER_PLATFORM_INDICATOR_H
#define APP_POCKET_FOLDER_PLATFORM_INDICATOR_H

#include <array>
#include <cstdint>

namespace XOS::PocketFolder::Platform {

/**
 * @brief Number of cached frames in a four-second cycle.
 */
inline constexpr unsigned kFrames = 20;

/**
 * @brief Physical square side at double menu-bar scale.
 */
inline constexpr int kSide = 40;

/**
 * @brief Straight RGBA bytes converted to each platform's expected icon format.
 */
using Pixels = std::array<std::uint8_t, kSide * kSide * 4>;

/**
 * @brief Get the monotone disk mask used as a menu bar template.
 * @return Transparent cutout around the activity light.
 */
[[nodiscard]] const Pixels& DriveMask();

/**
 * @brief Retrieve a rasterized drive with a smoothly varying green-to-gold activity light.
 * @param frame Frame index, wrapped modulo kFrames.
 * @return Read-only cached pixels.
 */
[[nodiscard]] const Pixels& Indicator(unsigned frame);

}  // namespace XOS::PocketFolder::Platform

#endif  // APP_POCKET_FOLDER_PLATFORM_INDICATOR_H
