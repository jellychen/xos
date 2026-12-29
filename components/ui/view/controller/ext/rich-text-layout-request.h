/**
 * @file rich-text-layout-request.h
 * @brief Captures native rich text layout inputs without retaining live UI elements.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_TEXT_LAYOUT_REQUEST_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_TEXT_LAYOUT_REQUEST_H

#include "modules/skparagraph/include/ParagraphStyle.h"

namespace XOS::UI::Detail {

/**
 * @brief Immutable wrap width and typography for background shaping.
 */
struct RichTextLayoutRequest {
    /**
     * @brief Compare an in-flight request against the live layout inputs.
     * @return True when both values compare equal.
     */
    bool operator==(const RichTextLayoutRequest&) const = default;

    /**
     * @brief Logical content width at the time of capture.
     */
    float width_;

    /**
     * @brief Paragraph typography, color, alignment and direction.
     */
    skia::textlayout::ParagraphStyle style_;
};

}

#endif
