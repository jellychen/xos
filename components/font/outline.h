/**
 * @file outline.h
 * @brief Preserves the oriented Bézier contours of a horizontal glyph run.
 */

#ifndef XOS_FONT_OUTLINE_H
#define XOS_FONT_OUTLINE_H

#include "point.h"

#include <vector>

namespace XOS::Font {

/**
 * @brief Identifies the operation ending at a path point.
 */
enum class Verb {
    /**
     * @brief Close the preceding contour, if any, and begin another.
     */
    MOVE,

    /**
     * @brief Connect the current point directly to the endpoint.
     */
    LINE,

    /**
     * @brief Follow a quadratic using the first control point.
     */
    QUADRATIC,

    /**
     * @brief Follow a cubic using both control points in order.
     */
    CUBIC
};

/**
 * @brief Stores one absolute path operation in model units, with Y pointing up.
 */
struct Curve {
    /**
     * @brief Selects the number of active controls.
     */
    Verb verb_ = Verb::MOVE;

    /**
     * @brief Destination, also the start point of the next segment.
     */
    Point end_{};

    /**
     * @brief Control nearest the start of a quadratic or cubic.
     */
    Point first_{};

    /**
     * @brief Control nearest the end of a cubic.
     */
    Point second_{};
};

/**
 * @brief Owned commands with implicit closure at each MOVE and at the end of the run.
 */
using Outline = std::vector<Curve>;

}

#endif
