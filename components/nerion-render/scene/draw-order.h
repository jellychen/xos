/**
 * @file draw-order.h
 * @brief Orders the camera's opaque, transmissive and blended draw queues.
 */

#ifndef NXR_RENDER_SCENE_DRAW_ORDER_H
#define NXR_RENDER_SCENE_DRAW_ORDER_H

#include "../adapter/draw.h"

#include <cstddef>
#include <optional>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Order camera draws and locate the first surface that samples the opaque backdrop.
 * @param draws Mutable draw range with final priorities and blend depths for this camera.
 * @return Offset of the first transmissive draw, or empty when no draw needs the backdrop.
 */
[[nodiscard]] std::optional<std::size_t> OrderDraws(std::span<Draw> draws);

}  // namespace XOS::Nerion::Detail
#endif
