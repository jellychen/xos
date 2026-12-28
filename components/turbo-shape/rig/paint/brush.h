/**
 * @file brush.h
 * @brief Specifies a brush on a posed mesh.
 */

#ifndef TS_RIG_PAINT_BRUSH_H
#define TS_RIG_PAINT_BRUSH_H

#include <cstdint>

namespace XOS::TS::Rig {

/**
 * @brief Operation applied before remaining unlocked weights are redistributed.
 */
enum class Tool {
    /**
     * @brief Blend towards the requested weight.
     */
    DRAW,
    /**
     * @brief Increase the active weight.
     */
    ADD,
    /**
     * @brief Decrease the active weight.
     */
    SUBTRACT,
    /**
     * @brief Blend towards the mean of adjacent logical vertices.
     */
    SMOOTH
};

/**
 * @brief Sets the surface radius, opacity and target for a stroke.
 */
struct Brush {
    /**
     * @brief Weight operation.
     */
    Tool tool_ = Tool::DRAW;

    /**
     * @brief Positive radius in posed mesh units.
     */
    double radius_ = 0.1;

    /**
     * @brief Opacity and requested weight in [0, 1].
     */
    double strength_ = 1;
    double weight_   = 1;
};

}

#endif
