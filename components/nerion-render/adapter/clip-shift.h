/**
 * @file clip-shift.h
 * @brief Apply a subpixel camera displacement without changing clip depth or W.
 */

#ifndef NXR_RENDER_ADAPTER_CLIP_SHIFT_H
#define NXR_RENDER_ADAPTER_CLIP_SHIFT_H

#include "../core/matrix.h"

#include <glm/vec2.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Offset projected X and Y by a W-scaled translation for perspective and orthographic draws.
 * @param transform Existing local-to-clip or world-to-clip transform.
 * @param shift Normalized device-coordinate offset.
 * @param pupil Depth-independent offset from a displaced entrance pupil.
 * @return Adjusted projection with the same near and far planes.
 */
[[nodiscard]] inline Matrix
ShiftClip(Matrix transform, glm::vec2 shift, glm::vec2 pupil = {}) noexcept {
    if (shift.x != 0 || shift.y != 0) {
        // The same two row operations apply to every column, leaving the depth row intact.
        for (int column = 0; column < 4; ++column) {
            transform[column].x += shift.x * transform[column].w;
            transform[column].y += shift.y * transform[column].w;
        }
    }
    transform[3].x += pupil.x;
    transform[3].y += pupil.y;
    return transform;
}

}  // namespace XOS::Nerion::Detail
#endif
