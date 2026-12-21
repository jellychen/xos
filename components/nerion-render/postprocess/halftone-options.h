/**
 * @file halftone-options.h
 * @brief Public controls for the RGB halftone image effect.
 */

#ifndef NXR_RENDER_POSTPROCESS_HALFTONE_OPTIONS_H
#define NXR_RENDER_POSTPROCESS_HALFTONE_OPTIONS_H

#include <array>
#include <numbers>

namespace XOS::Nerion {

/**
 * @brief Configure PostEffect::Halftone for a View or a composed frame.
 * @details Use the default options for the Three.js r187 dot pattern.
 */
struct HalftoneOptions {
    /**
     * @brief Shape of a single mark in the rotated sampling grid.
     */
    enum class Shape {
        DOT     = 1,  // Circular ink mark.
        ELLIPSE = 2,  // Elongated mark aligned to the grid.
        LINE    = 3,  // Band aligned to the grid.
        SQUARE  = 4,  // Square aligned to the grid.
        DIAMOND = 5   // Square rotated by a further 45 degrees.
    };

    /**
     * @brief Rule for combining screened color with the input image.
     */
    enum class Blend {
        LINEAR   = 1,  // Interpolate from source color to the marks.
        MULTIPLY = 2,  // Multiply mark intensity by source color.
        ADD      = 3,  // Add mark intensity and source color, bounded above by one.
        LIGHTER  = 4,  // Choose the greater channel value.
        DARKER   = 5   // Choose the lesser channel value.
    };

    /**
     * @brief Distance in physical pixels between adjacent marks, from 0.001 to 16384.
     */
    float radius_ = 4;

    /**
     * @brief Rotation in radians for the red, green and blue grids, respectively.
     */
    std::array<float, 3> rotations_{
        std::numbers::pi_v<float> / 12,
        std::numbers::pi_v<float> / 6,
        std::numbers::pi_v<float> / 4};

    /**
     * @brief Jitter magnitude from 0 to 1, relative to one quarter of the grid spacing.
     */
    float scatter_ = 0;

    /**
     * @brief Weight of the selected blend operation from 0 to 1.
     * @details At zero, linear returns the source and the other modes return the screened marks.
     */
    float blending_ = 1;

    /**
     * @brief Grid mark geometry and source blend operation.
     */
    Shape shape_ = Shape::DOT;
    Blend blend_ = Blend::LINEAR;

    /**
     * @brief Use the mean of the three resulting channels as the output tone.
     */
    bool grayscale_ = false;

    /**
     * @brief Bypass the effect when false, including any grayscale conversion.
     */
    bool enabled_ = true;
};

}  // namespace XOS::Nerion
#endif
