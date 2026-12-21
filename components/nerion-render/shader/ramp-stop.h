/**
 * @file ramp-stop.h
 * @brief Describe one stop of a scene-linear color ramp.
 */

#ifndef NXR_NERION_RENDER_SHADER_RAMP_STOP_H
#define NXR_NERION_RENDER_SHADER_RAMP_STOP_H

#include "../core/color.h"

namespace XOS::Nerion {

/**
 * @brief Supply two or more ordered stops to ShaderGraph::SetRamp.
 */
struct RampStop {
    /**
     * @brief Normalized location in the closed unit interval.
     */
    float position_{};

    /**
     * @brief Linear color at this position.
     */
    Color color_{};
};

}

#endif
