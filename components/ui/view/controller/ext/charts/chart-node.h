/**
 * @file chart-node.h
 * @brief Nodes shared by hierarchy and relationship charts.
 */

#ifndef NXR_UI_CHART_NODE_H
#define NXR_UI_CHART_NODE_H

#include <string>

namespace XOS::UI {

/**
 * @brief Named node addressed by its position in the input vector.
 */
struct ChartNode {
    /**
     * @brief Display label.
     */
    std::string name_;

    /**
     * @brief Nonnegative leaf weight for treemaps and isolated nodes.
     */
    double value_ = 1;
};

}

#endif
