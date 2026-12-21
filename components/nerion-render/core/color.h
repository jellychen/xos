/**
 * @file color.h
 * @brief Linear RGBA color with straight alpha. Use {1, 0, 0, 1} for opaque red.
 */

#ifndef NXR_RENDER_CORE_COLOR_H
#define NXR_RENDER_CORE_COLOR_H

namespace XOS::Nerion {

/**
 * @brief Linear RGBA color with straight alpha. Use {1, 0, 0, 1} for opaque red.
 */
struct Color {
    /**
     * @brief Red intensity.
     */
    float r_{};

    /**
     * @brief Green intensity.
     */
    float g_{};

    /**
     * @brief Blue intensity.
     */
    float b_{};

    /**
     * @brief Coverage in [0, 1].
     */
    float a_{1.0f};
};

}  // namespace XOS::Nerion
#endif
