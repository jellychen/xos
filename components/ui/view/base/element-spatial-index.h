/**
 * @file element-spatial-index.h
 * @brief Stores the bounds index shared by element picking and tile recordings.
 */

#ifndef NXR_UI_VIEW_BASE_ELEMENT_SPATIAL_INDEX_H
#define NXR_UI_VIEW_BASE_ELEMENT_SPATIAL_INDEX_H

#include "include/core/SkBBHFactory.h"

#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Immutable mapping from spatially grouped bounds to the current paint order.
 */
struct ChildSpatialIndex {
    /**
     * @brief Append the sibling ordinals whose paint bounds intersect a local rectangle.
     * @param region Query rectangle in the parent element's coordinates.
     * @param matches Output receiving additional ordinals in spatial order.
     */
    void Search(const SkRect& region, std::vector<int>& matches) const;

    /**
     * @brief Skia hierarchy indexed by spatial position.
     */
    sk_sp<SkBBoxHierarchy> bounds_;

    /**
     * @brief Paint ordinal for each spatial entry.
     */
    std::vector<int> paint_ordinals_;

    /**
     * @brief Transformed siblings in paint order for exact inverse-mapped point tests.
     */
    std::vector<int> transformed_ordinals_;
};

}

#endif
