/**
 * @file chart-link.h
 * @brief Directed edges used by hierarchy and relationship charts.
 */

#ifndef NXR_UI_CHART_LINK_H
#define NXR_UI_CHART_LINK_H

#include <cstddef>

namespace XOS::UI {

/**
 * @brief Connection between two zero-based node indices.
 */
struct ChartLink {
    /**
     * @brief Source node index.
     */
    std::size_t source_;

    /**
     * @brief Destination node index.
     */
    std::size_t target_;

    /**
     * @brief Positive connection weight. Use the default for unweighted links.
     */
    double value_ = 1;
};

}

#endif
