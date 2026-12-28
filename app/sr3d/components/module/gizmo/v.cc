/**
 * @file v.cc
 * @brief Project world axes onto the view plane and publish cardinal camera requests.
 */

#include "v.h"
#include "projection.h"
#include "../button/v.h"
#include "app/sr3d/event/action.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <stdexcept>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief SVG resource IDs, accessible names and axis colors in XYZ order.
 */
constexpr std::array kNames =
    {"view-x-pos", "view-y-pos", "view-z-pos", "view-x-neg", "view-y-neg", "view-z-neg"};
constexpr std::array             kFarNames  = {"view-x-far", "view-y-far", "view-z-far"};
constexpr std::array             kNearNames = {"view-x-near", "view-y-near", "view-z-near"};
constexpr std::array             kLabels    = {"+X", "+Y", "+Z", "−X", "−Y", "−Z"};
constexpr std::array<SkColor, 3> kColors    = {0xffff5269, 0xff97d94b, 0xff469bff};

}

/**
 * @brief Keep six focusable SVG targets alive across changes of mode and projection.
 * @param events Window channel for commands and camera snapshots.
 */
ViewGizmo::ViewGizmo(const std::shared_ptr<WindowEvents>& events) {
    SetAttribute("id", "view-gizmo");
    const auto send = ActionPublisher(events);
    for (int i = 0; i < 6; ++i) {
        const int  axis = i < 3 ? i + 1 : 2 - i;
        const auto node = Glyph(kNames[i], kLabels[i], Bind(send, Command::VIEW_AXIS, axis))
                              .Id(kNames[i])
                              .Width(kAxisTarget)
                              .Height(kAxisTarget)
                              .Radius(kAxisTarget / 2)
                              .Attr("position", "absolute")
                              .Attr("left", kAxisLength)
                              .Attr("top", kAxisLength)
                              .Attr("icon-color", "original")
                              .IconSize(i < 3 ? 18 : 16)
                              .Attr("hover-background", Tone("#28ffffff", "#20243d5a"))
                              .Attr("pressed-background", Tone("#60ffffff", "#5a273953"));
        std::string error;
        buttons_[i] = UI::BuildLayout(node, {}, error);
        if (!buttons_[i] || !AddChild(buttons_[i])) {
            throw std::runtime_error("Sr3D view gizmo: " + error);
        }
    }
    RefreshAppearance();
    Project({});
    camera_ = events->Subscribe<CameraChanged>(
        [this](const CameraChanged& event) { Project(event.Read()); });
}

/**
 * @brief Fit negative endpoints to the neutral editor surface and preserve axis hues.
 */
void ViewGizmo::RefreshAppearance() {
    for (std::size_t i = 0; i < buttons_.size(); ++i) {
        auto& button = buttons_[i];
        button->SetAttribute("hover-background", Tone("#28ffffff", "#20243d5a"));
        button->SetAttribute("pressed-background", Tone("#60ffffff", "#5a273953"));
        button->SetAttribute("focus-ring-color", Tone("#ffffff", "#296dcc"));
        if (i >= 3) {
            const auto name = labeled_[i - 3] ? kNearNames[i - 3] : kNames[i];
            button->SetAttribute("svg-icon", LoadIconSource(name, PaintTone(0xff303135, 0xfff6f8fb)));
        }
    }
    Invalidate();
}

/**
 * @brief Hide navigation during fixed registration and comparison.
 * @param canvas Active workspace rectangle.
 * @param available Enable free axis changes.
 */
void ViewGizmo::Present(const SkRect& canvas, bool available) {
    SetVisible(available);
    EditLayout([&](YGNodeRef node) {
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(node, YGEdgeLeft, canvas.right() - kCanvasInset - kGizmoSize);
        YGNodeStyleSetPosition(node, YGEdgeTop, canvas.top() + kCanvasInset);
        YGNodeStyleSetWidth(node, kGizmoSize);
        YGNodeStyleSetHeight(node, kGizmoSize);
    });
}

/**
 * @brief Position buttons and stems together, including near diagonal views.
 * @param pose Current camera orientation.
 */
void ViewGizmo::Project(const OrbitPose& pose) {
    const auto basis   = BasisFor(pose);
    const auto offsets = ProjectAxes(basis);
    order_             = AxisOrder(basis);
    for (int layer = 0; layer < 6; ++layer) {
        buttons_[order_[layer]]->SetZIndex(layer);
    }

    for (int i = 0; i < 3; ++i) {
        const auto point         = SkPoint::Make(offsets[i].x_, offsets[i].y_);
        offsets_[i]              = point;
        const bool  negativeNear = basis.eye_[i] < 0;
        const float separation   = 2 * point.length();
        /*
         * Only collapse coincident hit targets. At partial overlaps the rear
         * disc remains visible and the front disc receives the shared area.
         */
        const bool coincident = separation < .5f;
        buttons_[i]->SetVisible(!coincident || !negativeNear);
        buttons_[i + 3]->SetVisible(!coincident || negativeNear);
        buttons_[i]->SetTransform(SkMatrix::Translate(point.x(), point.y()));
        buttons_[i + 3]->SetTransform(SkMatrix::Translate(-point.x(), -point.y()));

        /*
         * An approaching hollow disc can cover the letter on the far side.
         * Retain the axis identity while keeping negative directions outlined.
         */
        const bool label = negativeNear && separation < 10.f;
        if (label != labeled_[i]) {
            labeled_[i]         = label;
            const auto positive = label ? kFarNames[i] : kNames[i];
            const auto negative = label ? kNearNames[i] : kNames[i + 3];
            buttons_[i]->SetAttribute("svg-icon", LoadIconSource(positive, SK_ColorWHITE));
            buttons_[i + 3]->SetAttribute("svg-icon", LoadIconSource(negative, PaintTone(0xff303135, 0xfff6f8fb)));
        }
    }
    Invalidate();
}

/**
 * @brief Use subdued negative stems and stronger positive direction lines.
 * @param canvas Native drawing context.
 * @param bounds Local logical bounds.
 */
void ViewGizmo::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    SkPaint line;
    line.setAntiAlias(true);
    line.setStrokeCap(SkPaint::kRound_Cap);
    const auto center = SkPoint::Make(bounds.centerX(), bounds.centerY());
    for (const int index : order_) {
        if (!buttons_[index]->IsVisible()) {
            continue;
        }
        const int  axis     = index % 3;
        const bool positive = index < 3;
        line.setColor(kColors[axis]);
        line.setAlphaf(positive ? .94f : .32f);
        line.setStrokeWidth(positive ? 1.8f : 1.f);
        canvas.drawLine(center, center + offsets_[axis] * (positive ? 1.f : -1.f), line);
    }
    line.setColor(PaintTone(0xffeef0f3, 0xff495567));
    canvas.drawCircle(center.x(), center.y(), 2, line);
}

}
