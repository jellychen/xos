/**
 * @file accessibility-hit.h
 * @brief Describes the result of a semantic hit test.
 */

#ifndef NXR_UI_PLATFORM_ACCESSIBILITY_HIT_H
#define NXR_UI_PLATFORM_ACCESSIBILITY_HIT_H

#include "accessibility-row-id.h"

#include <memory>
#include <optional>

namespace XOS::UI {

class Element;

/**
 * @brief Frontmost accessible control and its optional logical row.
 */
struct AccessibilityHit {
    /**
     * @brief Retained semantic element, or null on a miss.
     */
    std::shared_ptr<Element> element_;

    /**
     * @brief Logical row identity when a point intersects a virtual list item.
     */
    std::optional<AccessibilityRowId> row_;
};

}

#endif
