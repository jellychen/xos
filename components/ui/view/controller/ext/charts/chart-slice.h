/**
 * @file chart-slice.h
 * @brief Named values accepted by the pie and donut shortcuts.
 */

#ifndef NXR_UI_CHART_SLICE_H
#define NXR_UI_CHART_SLICE_H

#include <string>

namespace XOS::UI {

/**
 * @brief One nonnegative value and its legend label.
 */
struct ChartSlice {
    /**
     * @brief Label displayed in legends and tooltips.
     */
    std::string name_;

    /**
     * @brief Nonnegative magnitude used to allocate the slice's angular extent.
     */
    double value_ = 0;
};

}

#endif
