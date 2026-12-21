/**
 * @file trace-lobe.h
 * @brief Scattering data retained between lighting and continuation at one hit.
 */

#ifndef NXR_RENDER_TRACER_TRACE_LOBE_H
#define NXR_RENDER_TRACER_TRACE_LOBE_H

#include "trace-surface.h"

namespace XOS::Nerion::Detail {

/**
 * @brief One evaluated leaf. Radiometric gain and sampling probability differ for Add Shader.
 */
struct TraceLobe {
    /**
     * @brief Independently mapped normal, optical parameters and emission.
     */
    TraceSurface surface_;

    /**
     * @brief Graph contribution and normalized probability of sampling this lobe.
     */
    float weight_{}, probability_{};
};

}

#endif
