/**
 * @file v.cc
 * @brief Draw the visible parts of the tree one physical pixel wide.
 */

#include "v.h"
#include "../layout/v.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"

#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {

/** @brief Resolve a full row of rails in one draw, including the last sibling's elbow. */
class GuidesView final : public UI::Element {
public:

    /** @brief Retain only value metadata, never the tree, siblings or document. */
    explicit GuidesView(SceneBranch branch) : UI::Element(false, false), branch_(branch) {
        SetSize("100%", "100%");
    }

private:

    SceneBranch branch_;

    /** @brief Snap the stroke center to a device pixel at any backing scale. */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        const auto matrix = canvas.getTotalMatrix();
        const auto snap   = [](float value, float scale, float offset) {
            return scale > 0 ? (std::floor(value * scale + offset) + .5f - offset) / scale : value;
        };
        const auto x = [&](float v) { return snap(v, matrix.getScaleX(), matrix.getTranslateX()); };
        const float     middle = snap(bounds.centerY(), matrix.getScaleY(), matrix.getTranslateY());
        const float     arrow  = bounds.width() - 6;
        constexpr float step   = SceneBranch::kStep;
        SkPathBuilder   path;
        if (branch_.children_) {
            path.moveTo(x(arrow), middle + 8).lineTo(x(arrow), bounds.bottom());
        }
        if (branch_.depth_ >= 0) {
            const auto continues = [&](int level) {
                return (branch_.continuing_ & (std::uint64_t{1} << level)) != 0;
            };
            // At the narrowest widths keep the nearest parent and elide distant ancestors.
            float rail = arrow - step;
            for (int i = branch_.depth_ - 1; i >= 0 && rail >= 2 * step; --i) {
                rail -= step;
                if (continues(i)) {
                    path.moveTo(x(rail), 0).lineTo(x(rail), bounds.bottom());
                }
            }
            const float parent = x(arrow - step);
            const float end    = x(arrow + (branch_.expandable_ ? -7 : 2));
            path.moveTo(parent, 0);
            if (continues(branch_.depth_)) {
                path.lineTo(parent, bounds.bottom()).moveTo(parent, middle);
            } else {
                constexpr float radius = 5;
                path.lineTo(parent, middle - radius)
                    .quadTo(parent, middle, parent + radius, middle);
            }
            path.lineTo(end, middle);
        }
        SkPaint pen;
        pen.setStyle(SkPaint::kStroke_Style);
        pen.setStrokeWidth(0);
        pen.setAntiAlias(true);
        pen.setColor(PaintTone(0xff56565b, 0xffbcc2cb));
        canvas.drawPath(path.detach(), pen);
    }
};
}

/** @brief Reserve space on the right for the label, count, visibility and lock. */
float SceneBranch::Body(int depth, float width) noexcept {
    const auto limit = std::max(2.f, std::floor((width - 150) / kStep));
    return std::min(float(depth + 2), limit) * kStep + 6;
}

/** @brief The collection uses depth minus one and shares the first child's rail. */
Node SceneBranch::Guides(float width) const {
    return At(0, 0, Body(depth_, width), kSceneRowHeight)
        .OnCreate<UI::ElementGroup>([branch = *this](UI::ElementGroup& host) {
            host.AddChild(std::make_shared<GuidesView>(branch));
        });
}
}
