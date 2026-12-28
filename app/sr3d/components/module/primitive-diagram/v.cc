/**
 * @file v.cc
 * @brief Fit the shaded primitive and its measurement guides in one coordinate system.
 */

#include "v.h"
#include "app/sr3d/event/primitive.h"
#include "include/core/SkCanvas.h"
#include "include/effects/SkDashPathEffect.h"

#include <algorithm>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief One measurement segment in the 94 by 98 reference drawing.
 */
struct Dimension {
    float x_, y_, end_x_, end_y_;
};

/**
 * @brief Dimension order matches Primitive::Label. Empty slots control tessellation.
 */
constexpr Dimension kMeasures[8][3] = {
    {{17, 73, 44, 87}, {44, 87, 71, 73}, {83, 33, 83, 65}},
    {{42, 29, 13, 29}, {81, 29, 81, 69}},
    {{47, 49, 73, 27}},
    {{42, 69, 13, 69}, {81, 14, 81, 69}},
    {{47, 49, 18, 49}, {76, 49, 84, 41}},
    {{42, 29, 13, 29}, {81, 29, 81, 69}},
    {{15, 74, 44, 89}, {44, 89, 73, 74}, {83, 13, 83, 66}},
    {{41, 30, 23, 30}, {72, 30, 72, 68}}
};

/**
 * @brief Keep the drawing independent of the active mesh and camera.
 */
class Diagram final : public UI::Element {
public:

    /**
     * @brief Borrow the cached, immutable studio render for the selected generator.
     * @param kind Index in the primitive catalog.
     */
    explicit Diagram(int kind)
        : kind_(kind), image_(LoadLayer("primitive-" + std::to_string(kind))) {
        SetAttribute("id", "primitive-diagram");
        SetSize("100%", "100%");
    }

    /**
     * @brief Track editing separately from hovering so a draft retains its dimension.
     * @param index Represented object.
     * @param events Window channel, never owned by the drawing.
     */
    void Bind(int index, WindowEvents& events) {
        listener_ =
            events.Subscribe<PrimitiveHighlight>([this, index](const PrimitiveHighlight& event) {
                if (index != event.object_) {
                    return;
                }
                auto& target = event.editing_ ? editing_ : hover_;
                if (event.active_ || target == event.field_) {
                    target = event.active_ ? event.field_ : -1;
                    Invalidate();
                }
            });
    }

private:

    /**
     * @brief Draw guide endpoints against both the light faces and the dark chrome.
     * @param canvas Reference drawing surface.
     * @param line Dimension coordinates.
     * @param active Whether the corresponding input has focus.
     */
    static void Measure(SkCanvas& canvas, Dimension line, bool active) {
        const auto [x, y, u, v] = line;
        const auto ink          = active ? PaintTone(0xffffbf58, 0xff1558ac) : PaintTone(0xffc2c2bf, 0xff4f5b6a);
        SkPaint    pen;
        pen.setAntiAlias(true);
        pen.setColor(PaintTone(0xb51b1918, 0xe6ffffff));
        pen.setStrokeWidth(2.1f);
        canvas.drawLine(x, y, u, v, pen);
        pen.setColor(ink);
        pen.setStrokeWidth(active ? 1.45f : .95f);
        canvas.drawLine(x, y, u, v, pen);
        for (auto point : {
                 SkPoint{x, y},
                 SkPoint{u, v}
        }) {
            pen.setColor(PaintTone(0xff242220, 0xffffffff));
            canvas.drawCircle(point, 2.1f, pen);
            pen.setColor(ink);
            canvas.drawCircle(point, 1.48f, pen);
        }
    }

    /**
     * @brief Show the torus tube section and the subdivision direction on demand.
     * @param canvas Surface in illustration coordinates.
     * @param active Current parameter slot or minus one.
     */
    void Guides(SkCanvas& canvas, int active) const {
        SkPaint pen;
        pen.setAntiAlias(true);
        pen.setStyle(SkPaint::kStroke_Style);
        pen.setStrokeWidth(.75f);
        pen.setColor(PaintTone(0xff838386, 0xff677384));
        for (const auto& line : kMeasures[kind_]) {
            if (line.x_ > 0 && line.x_ == line.end_x_) {
                canvas.drawLine(line.x_ - 8, line.y_, line.x_ + 4, line.y_, pen);
                canvas.drawLine(line.x_ - 8, line.end_y_, line.x_ + 4, line.end_y_, pen);
            }
            if ((kind_ == 0 || kind_ == 6) && line.x_ != line.end_x_) {
                canvas.drawLine(line.x_, line.y_ - 6, line.x_, line.y_ + 4, pen);
                canvas.drawLine(line.end_x_, line.end_y_ - 6, line.end_x_, line.end_y_ + 4, pen);
            }
        }
        if (kind_ == 4) {
            pen.setColor(0xb3393736);
            pen.setStyle(SkPaint::kFill_Style);
            canvas.drawCircle(76, 49, 11, pen);
            pen.setStyle(SkPaint::kStroke_Style);
            pen.setColor(PaintTone(0xffefeadf, 0xff203e66));
            canvas.drawCircle(76, 49, 11, pen);
        }
        const bool count = active >= 0 && kMeasures[kind_][active].x_ == 0;
        if (kind_ == 4 || count) {
            constexpr float   kDash[] = {2, 2.5f};
            static const auto dash    = SkDashPathEffect::Make({kDash, 2}, 0);
            pen.setPathEffect(dash);
            pen.setColor(count ? 0xffffbf58 : 0xff292727);
            pen.setStrokeWidth(count ? 1.5f : 1.f);
            const SkRect ring = kind_ == 4   ? SkRect::MakeLTRB(18, 33, 76, 65)
                                : kind_ == 2 ? (active == 1 ? SkRect::MakeLTRB(32, 15, 62, 83)
                                                            : SkRect::MakeLTRB(13, 38, 81, 60))
                                : kind_ == 7 ? SkRect::MakeLTRB(23, 26, 59, 35)
                                : kind_ == 3 ? SkRect::MakeLTRB(13, 61, 71, 77)
                                             : SkRect::MakeLTRB(13, 19, 71, 39);
            canvas.drawOval(ring, pen);
        }
    }

    /**
     * @brief Scale once around the center and keep the longest dimension within the fields.
     * @param canvas Current UI canvas.
     * @param bounds Available logical rectangle.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        if (!image_ || bounds.isEmpty()) {
            return;
        }
        const float         scale  = std::min(bounds.width() / 94.f, bounds.height() / 98.f);
        const int           active = editing_ >= 0 ? editing_ : hover_;
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.translate(bounds.centerX() - 47 * scale, bounds.centerY() - 49 * scale);
        canvas.scale(scale, scale);
        canvas.drawImageRect(
            image_, SkRect::MakeWH(94, 98), SkSamplingOptions(SkFilterMode::kLinear));
        Guides(canvas, active);
        for (int i = 0; i < 3; ++i) {
            if (kMeasures[kind_][i].x_ > 0) {
                Measure(canvas, kMeasures[kind_][i], i == active);
            }
        }
    }

    /**
     * @brief Shape index, cached illustration and transient field indicators.
     */
    int                      kind_;
    sk_sp<SkImage>           image_;
    int                      hover_   = -1;
    int                      editing_ = -1;
    Subscriber::Subscription listener_;
};

}

/**
 * @brief Fit a reference drawing without stretching it on wide inspectors.
 * @param kind Generator type.
 * @return A shrinkable illustration column.
 */
Node PrimitiveDiagram(int kind) {
    return Build::Column()
        .Width(86)
        .Height(90)
        .Attr("flex-shrink", 1)
        .Attr("min-width", 62)
        .OnCreate<UI::ElementGroup>(
            [kind](UI::ElementGroup& host) { host.AddChild(std::make_shared<Diagram>(kind)); });
}

/**
 * @brief Wire only the drawing currently visible in this workspace.
 * @param root Inspector root.
 * @param index Selected object index.
 * @param events Window channel.
 */
void BindPrimitiveDiagram(UI::ElementGroup& root, int index, WindowEvents& events) {
    if (auto diagram = std::dynamic_pointer_cast<Diagram>(root.FindViewById("primitive-diagram"))) {
        diagram->Bind(index, events);
    }
}

}
