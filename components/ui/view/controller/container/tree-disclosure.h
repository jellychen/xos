/**
 * @file tree-disclosure.h
 * @brief Track the range changed by a single tree expansion.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_TREE_DISCLOSURE_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_TREE_DISCLOSURE_H

#include <cstdint>

namespace XOS::UI::Detail {

/**
 * @brief Track the range changed by a single tree expansion.
 */
struct TreeDisclosure {
    /**
     * @brief First row whose visibility changes.
     */
    std::uint32_t first_;

    /**
     * @brief Exclusive upper bound of the affected subtree.
     */
    std::uint32_t end_;

    /**
     * @brief Signed change in the visible row count.
     */
    std::int32_t delta_;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_TREE_DISCLOSURE_H
