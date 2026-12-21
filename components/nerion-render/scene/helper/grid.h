/**
 * @file grid.h
 * @brief Draw a square XZ grid centered at the origin.
 */

#ifndef NXR_RENDER_SCENE_HELPER_GRID_H
#define NXR_RENDER_SCENE_HELPER_GRID_H

#include "../../renderable/line.h"

namespace XOS::Nerion {

/**
 * @brief Draw a square XZ grid centered at the origin.
 * @details Attach to a Scene with CreateChild<GridHelper>().
 */
class GridHelper final : public Line {
public:

    /**
     * @brief Create a grid with the Three.js default sRGB grays decoded to linear color.
     * @param size Full width and depth in scene units.
     * @param divisions Positive number of cells per axis.
     * @param center Color of the central axes when the cell count is even.
     * @param line Color of the remaining grid lines.
     */
    explicit GridHelper(
        float    size      = 10,
        unsigned divisions = 10,
        Color    center    = {0.05780543f, 0.05780543f, 0.05780543f},
        Color    line      = {0.24620133f, 0.24620133f, 0.24620133f});
};

}  // namespace XOS::Nerion
#endif
