/**
 * @file accessibility-text.h
 * @brief Describes editable text without copying its contents into a semantic snapshot.
 */

#ifndef NXR_UI_PLATFORM_ACCESSIBILITY_TEXT_H
#define NXR_UI_PLATFORM_ACCESSIBILITY_TEXT_H

#include <cstddef>
#include <utility>

namespace XOS::UI {

/**
 * @brief Committed text length and selection reported to native accessibility.
 */
struct AccessibilityText {
    /**
     * @brief Length of the committed value in UTF-16 code units.
     */
    std::size_t length_ = 0;

    /**
     * @brief Half-open selected UTF-16 range in document order.
     */
    std::pair<std::size_t, std::size_t> selection_;
};

}

#endif
