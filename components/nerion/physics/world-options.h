/**
 * @file world-options.h
 * @brief Timing and gravity configuration independent of render frame pacing.
 */

#ifndef NXR_PHYSICS_WORLD_OPTIONS_H
#define NXR_PHYSICS_WORLD_OPTIONS_H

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

    /** @brief Contacts slower than this speed settle without restitution (world units/s). */
    float min_bounce_speed_{1.f};

    /** @brief Jolt point velocity threshold for sleeping (world units/s). */
    float sleep_speed_{.03f};
};

}  // namespace XOS::Nerion
#endif
