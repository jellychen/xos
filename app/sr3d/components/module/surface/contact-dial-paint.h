#pragma once
#include "contact-dial.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

namespace XOS::Sr3d::Detail {
inline void PaintContactDial(SkCanvas& canvas, const ContactDial& dial) {
    SkPaint pen;
    pen.setAntiAlias(true);
    pen.setStyle(SkPaint::kStroke_Style);
    const float width = dial.hot_ || dial.active_ ? 3.f : 1.75f;
    pen.setColor(0x66101520);
    pen.setStrokeWidth(width + 1.5f);
    canvas.drawCircle(dial.center_.x, dial.center_.y, dial.radius, pen);
    pen.setColor(dial.active_ ? 0xffffd454 : dial.hot_ ? 0xffffffff : 0xdef8f9fc);
    pen.setStrokeWidth(width);
    canvas.drawCircle(dial.center_.x, dial.center_.y, dial.radius, pen);
}
}
