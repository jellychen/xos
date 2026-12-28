/**
 * @file raycast-outputs.h
 * @brief Expose the nearest intersection of a material ray as graph sockets.
 */

#ifndef NXR_NERION_RENDER_SHADER_RAYCAST_OUTPUTS_H
#define NXR_NERION_RENDER_SHADER_RAYCAST_OUTPUTS_H

#include "shader-node.h"

namespace XOS::Nerion {

/**
 * @brief Five outputs sharing a query in the originating graph's node pool.
 */
struct RaycastOutputs {
    /**
     * @brief One when a surface was found within the requested interval.
     */
    ShaderLink is_hit_;

    /**
     * @brief One when the nearest surface belongs to this object instance.
     */
    ShaderLink self_hit_;

    /**
     * @brief Ray parameter at the first hit, or the requested length on a miss.
     */
    ShaderLink hit_distance_;

    /**
     * @brief World-space intersection position, or zero on a miss.
     */
    ShaderLink hit_position_;

    /**
     * @brief Oriented shading normal at the intersection, or zero on a miss.
     */
    ShaderLink hit_normal_;
};

}

#endif
