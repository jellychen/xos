/**
 * @file tone-mapping.h
 * @brief Curve applied to the linear HDR frame before writing the final image.
 */

#ifndef NXR_RENDER_TONE_MAPPING_H
#define NXR_RENDER_TONE_MAPPING_H

namespace XOS::Nerion {

/**
 * @brief Select a display-referred tone-mapping operator.
 * @details Built-in values are passed to the final output shader on all backends.
 */
enum class ToneMapping {
    /**
     * @brief Write color without a tone-mapping curve.
     */
    NONE = 0,

    /**
     * @brief ACES filmic fit with the Three.js r187 exposure convention.
     */
    ACES_FILMIC = 1,

    /**
     * @brief Reinhard compression of positive scene-linear values.
     */
    REINHARD = 2,

    /**
     * @brief Apply exposure and clip scene-linear values to the display range.
     */
    LINEAR = 3,

    /**
     * @brief Apply the Hejl–Burgess-Dawson filmic curve in the Three.js linear-output convention.
     */
    CINEON = 4,

    /**
     * @brief Apply the Three.js AgX base look with its Rec. 2020 working primaries.
     */
    AGX = 5,

    /**
     * @brief Apply Khronos PBR Neutral for faithful midtones and compressed highlights.
     */
    NEUTRAL = 6,

    /**
     * @brief Evaluate the program installed by Isolated::SetCustomToneMapping.
     * @details If no program is installed, the curve leaves the input color unchanged.
     */
    CUSTOM = 7,
};

}  // namespace XOS::Nerion
#endif
