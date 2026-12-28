/**
 * @file v.cc
 * @brief Make source features legible against both dark geometry and bright highlights.
 */
#include "v.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"

#include <algorithm>

namespace XOS::Sr3d::Detail {

/**
 * @brief Mount above the GPU result without taking any layout space.
 */
FindingMarker::FindingMarker() {
    SetSize("100%", "100%");
    SetAttribute("position", "absolute");
}

/**
 * @brief Replace the marker without retaining a reference to the worker result.
 * @param focus Either a verified feature or the exit request.
 */
void FindingMarker::Select(const InspectionFocus& focus) {
    focus_ = focus;
    points_.clear();
    Invalidate();
}

/**
 * @brief Draw each source ring separately so contact pairs never gain spurious edges.
 * @param canvas Native display canvas.
 * @param bounds Local coordinates of the viewport.
 */
void FindingMarker::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    const auto* site = Site();
    if (!site) {
        return;
    }
    // Use contrasting line luminance to distinguish both sides of a contact pair.
    constexpr SkColor color = 0xff4795ff;
    SkAutoCanvasRestore saved(&canvas, true);
    canvas.clipRect(bounds);
    SkPaint pen;
    pen.setAntiAlias(true);
    pen.setStrokeCap(SkPaint::kRound_Cap);
    pen.setStrokeJoin(SkPaint::kRound_Join);
    const auto draw = [&](unsigned start, unsigned end, SkColor ink) {
        if (start >= end || end > points_.size()) {
            return;
        }
        /*
         * A close view may clip only part of a long loop. Stroke visible runs
         * separately so clipping cannot invent a closing segment or filled face.
         */
        SkPathBuilder path;
        bool          clipped = false;
        unsigned      visible = 0;
        auto          anchor  = start;
        for (unsigned i = start; i < end; ++i) {
            if (!points_[i]) {
                clipped = true;
                continue;
            }
            if (i == start || !points_[i - 1]) {
                path.moveTo(*points_[i]);
            } else {
                path.lineTo(*points_[i]);
            }
            anchor = i;
            ++visible;
        }
        if (!visible) {
            return;
        }
        const auto count = end - start;
        if (count > 2) {
            if (!clipped) {
                path.close();
            } else if (points_[start] && points_[end - 1]) {
                path.lineTo(*points_[start]);
            }
        }
        const auto outline = path.detach();
        const auto box     = outline.getBounds();
        if (visible == 1 || std::max(box.width(), box.height()) < 5.f) {
            /*
             * Collapsed edges and isolated points still have a readable fixed-size locator.
             */
            const auto p = *points_[anchor];
            pen.setStyle(SkPaint::kFill_Style);
            pen.setColor(SkColorSetA(ink, 64));
            canvas.drawCircle(p, 13, pen);
            pen.setColor(0xda111112);
            canvas.drawCircle(p, 6, pen);
            pen.setColor(ink);
            canvas.drawCircle(p, 4.5f, pen);
            pen.setColor(SK_ColorWHITE);
            canvas.drawCircle(p, 2, pen);
            return;
        }
        if (count > 2 && !clipped) {
            pen.setStyle(SkPaint::kFill_Style);
            pen.setColor(SkColorSetA(ink, 58));
            canvas.drawPath(outline, pen);
        }
        pen.setStyle(SkPaint::kStroke_Style);
        pen.setColor(0xc4111112);
        pen.setStrokeWidth(4.5f);
        canvas.drawPath(outline, pen);
        pen.setColor(ink);
        pen.setStrokeWidth(2.5f);
        canvas.drawPath(outline, pen);
        pen.setStyle(SkPaint::kFill_Style);

        /*
         * The contour itself carries dense boundaries. Thousands of vertex disks
         * would cover the patch and make the line appear much thicker.
         */
        if (visible > 16) {
            return;
        }
        for (unsigned i = start; i < end; ++i) {
            if (!points_[i]) {
                continue;
            }
            pen.setColor(0xff111112);
            canvas.drawCircle(*points_[i], 3.6f, pen);
            pen.setColor(ink);
            canvas.drawCircle(*points_[i], 2.6f, pen);
        }
    };
    draw(0, site->first_, color);
    draw(site->first_, site->count_, SK_ColorWHITE);
}

}
