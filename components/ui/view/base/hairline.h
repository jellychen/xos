/**
 * @file hairline.h
 * @brief Keeps a divider one physical pixel wide on mixed-DPI desktop displays.
 */

#ifndef XOS_UI_VIEW_BASE_HAIRLINE_H
#define XOS_UI_VIEW_BASE_HAIRLINE_H

#include "element.h"
#include <algorithm>
#include <cmath>
#include <include/core/SkCanvas.h>
#include <include/core/SkPaint.h>

namespace XOS::UI {

/**
 * @brief A device-pixel divider that reserves one logical unit in the layout.
 */
class Hairline final : public Element {
public:

    /**
     * @brief Reserve one layout unit without rounding the painted stroke up to a full point.
     * @param color Line color.
     * @param vertical Draw a vertical rule.
     * @param dashed Use three-point marks separated by three-point gaps.
     */
    explicit Hairline(SkColor color, bool vertical = false, bool dashed = false)
        : color_(color), vertical_(vertical), dashed_(dashed) {
        SetAttribute(vertical ? "width" : "height", "1");
        SetAttribute("flex-shrink", "0");
    }

private:

    /**
     * @brief Draw a device hairline, leaving the remaining fraction of the layout unit transparent.
     * @param canvas Local drawing surface.
     * @param bounds Top-left aligned local content bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        /*
         * A zero-width stroke centered on the clipping boundary can be discarded
         * by Metal. Fill the first device pixel entirely inside the reserved strip.
         */
        const auto& transform = canvas.getTotalMatrix();
        const float scale     = std::abs(vertical_ ? transform.getScaleX() : transform.getScaleY());
        const float pixel     = 1.f / std::max(1.f, scale);
        SkPaint     paint;
        paint.setColor(color_);
        paint.setAntiAlias(false);
        if (dashed_) {
            const auto length = vertical_ ? bounds.height() : bounds.width();
            for (float at = 0; at < length; at += 6) {
                const float end = std::min(at + 3, length);
                canvas.drawRect(
                    vertical_ ? SkRect::MakeLTRB(0, at, pixel, end)
                              : SkRect::MakeLTRB(at, 0, end, pixel),
                    paint);
            }
            return;
        }
        canvas.drawRect(
            SkRect::MakeWH(vertical_ ? pixel : bounds.width(), vertical_ ? bounds.height() : pixel),
            paint);
    }

    /**
     * @brief Stroke color.
     */
    SkColor color_;

    /**
     * @brief Orientation in logical space.
     */
    bool vertical_;

    /**
     * @brief Whether dashed is active for the hairline.
     */
    bool dashed_;
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_BASE_HAIRLINE_H
