/**
 * @file orientation.h
 * @brief Defines discrete device orientations.
 */

#ifndef XOS_SENSORS_ORIENTATION_H
#define XOS_SENSORS_ORIENTATION_H

namespace XOS::Sensors {

/**
 * @brief Describes the side of the device pointing upward.
 */
enum class Orientation {
    /**
     * @brief No stable orientation has been established.
     */
    UNDEFINED,
    /**
     * @brief The top edge points up.
     */
    TOP_UP,
    /**
     * @brief The top edge points down.
     */
    TOP_DOWN,
    /**
     * @brief The left edge points up.
     */
    LEFT_UP,
    /**
     * @brief The right edge points up.
     */
    RIGHT_UP,
    /**
     * @brief The face points up.
     */
    FACE_UP,
    /**
     * @brief The face points down.
     */
    FACE_DOWN,
};

}  // namespace XOS::Sensors

#endif
