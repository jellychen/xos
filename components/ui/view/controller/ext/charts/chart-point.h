/**
 * @file chart-point.h
 * @brief Data coordinates and labels shared by two-dimensional series.
 */

#ifndef NXR_UI_CHART_POINT_H
#define NXR_UI_CHART_POINT_H

#include <string>

namespace XOS::UI {

/**
 * @brief One item of a chart series.
 */
struct ChartPoint {
    /**
     * @brief Numeric x coordinate, or zero-based category index. Unused for radial series.
     */
    double x_ = 0;

    /**
     * @brief Value, or NaN to leave a gap.
     */
    double y_ = 0;

    /**
     * @brief Optional item label, used for slices and tooltips.
     */
    std::string label_;
};

}

#endif
