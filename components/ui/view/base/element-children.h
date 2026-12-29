/**
 * @file element-children.h
 * @brief Stores a retained sibling order and its sparse frame-dispatch index.
 */

#ifndef NXR_UI_VIEW_BASE_ELEMENT_CHILDREN_H
#define NXR_UI_VIEW_BASE_ELEMENT_CHILDREN_H

#include "include/core/SkPoint.h"

#include <cstddef>
#include <memory>
#include <vector>

namespace XOS::UI {

class Element;

namespace Detail {

/**
 * @brief Allocated only for a parent with children. Active traversals retain the same list.
 */
struct ElementChildren {
    /**
     * @brief Owned children in tree order, excluding changes made to a replacement snapshot.
     */
    std::vector<std::shared_ptr<Element>> order_;

    /**
     * @brief Optional layout and traversal subset, ordered independently of the ownership list.
     */
    std::shared_ptr<const std::vector<std::shared_ptr<Element>>> layout_order_;

    /**
     * @brief Tree-order indices of direct child branches with a frame source, when cached.
     */
    std::shared_ptr<const std::vector<std::size_t>> frame_indices_;

    /**
     * @brief Fractional parent origin used when snapping the current child bounds.
     */
    SkPoint layout_remainder_{0, 0};
};

}

}

#endif
