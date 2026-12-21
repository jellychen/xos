/**
 * @file polar-grid.h
 * @brief Draw alternating spokes and concentric circles in the XZ plane.
 */

#ifndef NXR_RENDER_SCENE_HELPER_POLAR_GRID_H
#define NXR_RENDER_SCENE_HELPER_POLAR_GRID_H

#include "../../renderable/line.h"

namespace XOS::Nerion {

/**
 * @brief Draw alternating spokes and concentric circles in the XZ plane.
 * @details Attach to a Scene with CreateChild<PolarGridHelper>().
 */
class PolarGridHelper final : public Line {
public:

    /**
     * @brief Create a circular grid, optionally omitting spokes or rings.
     * @param radius Outer radius in scene units.
     * @param sectors Number of radial spokes. Zero or one hides the spokes.
     * @param rings Number of concentric rings.
     * @param divisions Straight segments per ring, at least three when rings are visible.
     * @param first Tint of odd spokes and rings.
     * @param second Tint of even spokes and rings, including the outer circle.
     */
    explicit PolarGridHelper(
        float    radius    = 10,
        unsigned sectors   = 16,
        unsigned rings     = 8,
        unsigned divisions = 64,
        Color    first     = {0.05780543f, 0.05780543f, 0.05780543f},
        Color    second    = {0.24620133f, 0.24620133f, 0.24620133f});
};

}  // namespace XOS::Nerion
#endif
