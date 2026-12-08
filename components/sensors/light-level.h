/**
 * @file light-level.h
 * @brief Defines qualitative ambient-light levels.
 */

#ifndef XOS_SENSORS_LIGHT_LEVEL_H
#define XOS_SENSORS_LIGHT_LEVEL_H

namespace XOS::Sensors {

/**
 * @brief Describes ambient lighting from darkest to brightest.
 */
enum class LightLevel {
    /**
     * @brief The source could not classify the light.
     */
    UNDEFINED,
    /**
     * @brief A dark room.
     */
    DARK,
    /**
     * @brief Dim light.
     */
    TWILIGHT,
    /**
     * @brief Normal indoor light.
     */
    LIGHT,
    /**
     * @brief Bright indoor light.
     */
    BRIGHT,
    /**
     * @brief Direct sunlight or equivalent illumination.
     */
    SUNNY,
};

}  // namespace XOS::Sensors

#endif
