/**
 * @file chart-item.h
 * @brief Original data identity returned by chart picking.
 */

#ifndef NXR_UI_CHART_ITEM_H
#define NXR_UI_CHART_ITEM_H

#include <cstddef>

namespace XOS::UI {

/**
 * @brief Stable indices within the current series snapshot.
 */
struct ChartItem {
    /**
     * @brief Series position.
     */
    std::size_t series_;

    /**
     * @brief Point position within the series.
     */
    std::size_t point_;

    /**
     * @brief Compare the stored values for equality.
     * @return True when both values compare equal.
     */
    bool operator==(const ChartItem&) const noexcept = default;
};

}

#endif
