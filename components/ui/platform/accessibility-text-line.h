/**
 * @file accessibility-text-line.h
 * @brief Describes a wrapped visual line for native accessibility navigation.
 */

#ifndef NXR_UI_PLATFORM_ACCESSIBILITY_TEXT_LINE_H
#define NXR_UI_PLATFORM_ACCESSIBILITY_TEXT_LINE_H

#include <cstddef>

namespace XOS::UI {

/**
 * @brief Selects how to locate a visual line in an editor.
 */
enum class AccessibilityTextLineQuery {
    /**
     * @brief Resolve a zero-based visual line number.
     */
    NUMBER,

    /**
     * @brief Resolve the line containing a UTF-16 position.
     */
    OFFSET,
};

/**
 * @brief Visual line number and its half-open UTF-16 range.
 */
struct AccessibilityTextLine {
    /**
     * @brief Zero-based visual line number from the beginning of the display.
     */
    std::size_t number_;

    /**
     * @brief First committed UTF-16 code unit represented by the line.
     */
    std::size_t first_;

    /**
     * @brief Exclusive committed end, including any line separator.
     */
    std::size_t last_;
};

}

#endif
