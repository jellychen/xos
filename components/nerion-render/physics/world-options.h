/**
 * @file world-options.h
 * @brief Timing and gravity configuration independent of render frame pacing.
 */

#ifndef NXR_RENDER_PHYSICS_WORLD_OPTIONS_H
#define NXR_RENDER_PHYSICS_WORLD_OPTIONS_H

#include "../core/vec3.h"

namespace XOS::Nerion {

/**
 * @brief Tune fixed simulation time and bound the work of a single host tick.
 */
struct PhysicsWorldOptions {
    /**
     * @brief Constant acceleration in world units per second squared.
     */
    Vec3 gravity_{0, -9.81f, 0};

    /**
     * @brief Constant duration of each solver step in seconds.
     */
    float fixed_step_{1.0f / 60.0f};

    /**
     * @brief Maximum number of fixed steps performed by one call to PhysicsWorld::Step.
     */
    unsigned max_substeps_{4};

    /**
     * @brief Start the solver running. Disabled worlds can still be edited and queried.
     */
    bool enabled_{true};
};

}  // namespace XOS::Nerion
#endif
