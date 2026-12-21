/**
 * @file object-info-outputs.h
 * @brief Expose Object Info sockets from one shared graph node.
 */

#ifndef NXR_NERION_RENDER_SHADER_OBJECT_INFO_OUTPUTS_H
#define NXR_NERION_RENDER_SHADER_OBJECT_INFO_OUTPUTS_H

#include "shader-node.h"

namespace XOS::Nerion {

/**
 * @brief Links resolved for the object and material at the current hit.
 */
struct ObjectInfoOutputs {
    /**
     * @brief World position of the placement origin.
     */
    ShaderLink location_;

    /**
     * @brief Linear display color of the object.
     */
    ShaderLink color_;

    /**
     * @brief Alpha component of the display color.
     */
    ShaderLink alpha_;

    /**
     * @brief Pass index assigned to the object.
     */
    ShaderLink object_index_;

    /**
     * @brief Pass index assigned to the selected material.
     */
    ShaderLink material_index_;

    /**
     * @brief Stable variation in the unit interval for this placement.
     */
    ShaderLink random_;
};

}  // namespace XOS::Nerion

#endif
