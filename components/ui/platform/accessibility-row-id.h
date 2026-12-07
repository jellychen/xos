/**
 * @file accessibility-row-id.h
 * @brief Identifies a logical accessibility row without retaining its realized view.
 */

#ifndef NXR_UI_PLATFORM_ACCESSIBILITY_ROW_ID_H
#define NXR_UI_PLATFORM_ACCESSIBILITY_ROW_ID_H

#include <cstddef>
#include <cstdint>

namespace XOS::UI {

/**
 * @brief Row identity scoped to one accessible list element.
 */
struct AccessibilityRowId {
    /**
     * @brief Generation of the model from which this handle was obtained.
     */
    std::uint64_t generation_ = 0;

    /**
     * @brief Zero-based index in that model.
     */
    std::size_t index_ = 0;
};

}

#endif
