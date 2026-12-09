/**
 * @file switch.cc
 * @brief Renders a semantic on/off switch through Skia.
 */

#include "switch.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

namespace XOS::UI {

/**
 * @brief Reuse binary checked state with a switch indicator.
 * @param text Initial UTF-8 caption.
 */
Switch::Switch(std::string_view text) : CheckBox(text) {
}

/**
 * @brief Render a rounded track and selected or unselected thumb position.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Logical bounds reserved for the indicator.
 */
void Switch::DrawIndicator(SkCanvas& canvas, const SkRect& bounds) const {
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(IsChecked() ? GetButtonColor() : SkColorSetRGB(179, 186, 199));
    paint.setAlphaf(IsEnabled() ? 1.f : 0.45f);
    const float radius = bounds.height() / 2;
    canvas.drawRoundRect(bounds, radius, radius, paint);
    paint.setColor(SK_ColorWHITE);
    canvas.drawCircle(
        IsChecked() ? bounds.right() - radius : bounds.left() + radius,
        bounds.centerY(),
        radius - 2,
        paint);
}

}
