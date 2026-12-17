/**
 * @file corner.h
 * @brief Input attributes and their resolved destination in a chart.
 */

#ifndef TS_UNFOLD_CORNER_H
#define TS_UNFOLD_CORNER_H

#include "chart.h"
#include "uv.h"

namespace XOS::TS::Detail {

/**
 * @brief Associates a submitted face corner with its chart and output pair.
 */
struct Corner {
    /**
     * @brief Key.
     */
    UV::Key key_;

    /**
     * @brief Point.
     */
    Position point_;

    /**
     * @brief Original.
     */
    Texel original_;

    /**
     * @brief Target of the current operation.
     */
    float* target_;

    /**
     * @brief Contribution to the weighted sum.
     */
    double weight_;

    /**
     * @brief Flag controlling pinned.
     */
    bool pinned_;

    /**
     * @brief Current selection state.
     */
    bool selected_;

    /**
     * @brief Chart.
     */
    int chart_ = -1;

    /**
     * @brief Local.
     */
    int local_ = -1;
};
}

#endif
