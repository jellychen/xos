/**
 * @file accessibility-list.h
 * @brief Describes the logical extent of a virtual accessibility list.
 */

#ifndef NXR_UI_BACKEND_ACCESSIBILITY_LIST_H
#define NXR_UI_BACKEND_ACCESSIBILITY_LIST_H

#include <cstddef>
#include <cstdint>

namespace XOS::UI {

/**
 * @brief Snapshot of a logical list without allocating semantic rows.
 */
struct AccessibilityList {
    /**
     * @brief Identity of the current row model and semantic callbacks.
     */
    std::uint64_t generation_ = 0;

    /**
     * @brief Number of logical rows, including those outside the viewport.
     */
    std::size_t count_ = 0;

    /**
     * @brief First intersecting row before clipping by ancestors.
     */
    std::size_t visible_begin_ = 0;

    /**
     * @brief Exclusive end of the intersecting rows before clipping by ancestors.
     */
    std::size_t visible_end_ = 0;

    /**
     * @brief Logical rows carry a disclosure level.
     */
    bool outline_ = false;
};

}

#endif
