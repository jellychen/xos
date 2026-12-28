/**
 * @file v.cc
 * @brief Position the canvas and inspector around a persistent resize handle.
 */

#include "v.h"
#include "app/sr3d/event/scene-extent.h"
#include "app/sr3d/historical/items/workspace.h"
#include "../base/metrics.h"

#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Outer margin and full interactive gutter in logical points.
 */
constexpr float kEdge = kPanelGap;
constexpr float kGap  = kPanelGap;
// The painted gap shrinks independently from the eight-point drag target.
constexpr float kBleed = (8.f - kGap) / 2;

/**
 * @brief Preserve three axis fields and the compact sculpt header.
 */
constexpr float kMinScene     = 120;
constexpr float kMinInspector = 288;
constexpr float kMinCanvas    = 594;
constexpr float kMaxInspector = 520;

}

/**
 * @brief Leave the whole gutter available for cross-platform pointer capture.
 */
WorkspaceDivider::WorkspaceDivider(const std::shared_ptr<WindowEvents>& events, PaneAxis axis)
    : axis_(axis), events_(events) {
    const bool vertical = axis == PaneAxis::SCENE_HEIGHT;
    preferred_          = DefaultExtent();
    minimum_            = vertical ? kMinScene : kMinInspector;
    restore_            = events->Subscribe<RestorePane>([this](const RestorePane& change) {
        if (change.axis_ == axis_) {
            dragging_  = false;
            preferred_ = change.extent_;
            LayoutPane();
        }
    });
    if (vertical) {
        disclosure_ = events->Subscribe<SceneExtent>([this](const SceneExtent& frame) {
            /*
             * Interpolate the constrained endpoints to avoid a delay when a tall tree
             * is limited by the properties below it. Preserve a hand-sized viewport.
             */
            if (!dragging_ && preferred_ == 0) {
                LayoutScene(std::lerp(
                    std::clamp(frame.closed_, minimum_, maximum_),
                    std::clamp(frame.open_, minimum_, maximum_),
                    frame.fraction_));
            }
        });
    }
    SetAttribute("id", vertical ? "scene-divider" : "workspace-divider");
    SetFocusable(true);
    SetCursorStyle(vertical ? "row-resize" : "col-resize");
    EditLayout([vertical](YGNodeRef node) {
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        if (vertical) {
            YGNodeStyleSetHeight(node, kGap + 2 * kBleed);
        } else {
            YGNodeStyleSetWidth(node, kGap + 2 * kBleed);
            YGNodeStyleSetPosition(node, YGEdgeTop, kTitleHeight);
            YGNodeStyleSetPosition(node, YGEdgeBottom, kStatusHeight);
        }
    });
}

float WorkspaceDivider::DefaultExtent() const {
    return axis_ == PaneAxis::SCENE_HEIGHT ? 0 : kDefaultWidth;
}

float WorkspaceDivider::Extent() const {
    return std::clamp(preferred_ == 0 ? natural_ : preferred_, minimum_, maximum_);
}

void WorkspaceDivider::ArrangeScene(
    const SkRect&                       inspector,
    const std::shared_ptr<UI::Element>& scene,
    float                               natural) {
    constexpr float properties = 180;
    scene_                     = scene;
    natural_                   = natural;
    maximum_                   = std::max(minimum_, inspector.height() - properties - kGap);
    EditLayout([&](YGNodeRef node) {
        YGNodeStyleSetPosition(node, YGEdgeLeft, inspector.left());
        YGNodeStyleSetWidth(node, inspector.width());
    });
    LayoutPane();
}

void WorkspaceDivider::LayoutPane() {
    const float extent = Extent();
    if (axis_ == PaneAxis::SIDEBAR_WIDTH) {
        EditLayout([this, extent](YGNodeRef node) {
            YGNodeStyleSetPosition(node, YGEdgeRight, trailing_ + kEdge + extent - kBleed);
        });
    } else {
        LayoutScene(extent);
    }
}

/**
 * @brief Apply the shared animated height without recording a resize gesture.
 * @param extent Visible height in logical points.
 */
void WorkspaceDivider::LayoutScene(float extent) {
    if (const auto scene = scene_.lock()) {
        scene->EditLayout([extent](YGNodeRef node) { YGNodeStyleSetHeight(node, extent); });
        EditLayout([extent](YGNodeRef node) {
            YGNodeStyleSetPosition(node, YGEdgeTop, kTitleHeight + extent - kBleed);
        });
    }
}

/**
 * @brief Preserve the preferred width when the window temporarily constrains it.
 * @param size Logical client size.
 * @param trailing Width reserved after the inspector in logical points.
 * @return Non-overlapping pane bounds on the same grid as the drag target.
 */
WorkspaceBounds WorkspaceDivider::Arrange(SkSize size, float trailing, bool collapsed) {
    if (collapsed) {
        // Put both the inspector and its drag target outside the visible canvas.
        EditLayout([](YGNodeRef node) { YGNodeStyleSetPosition(node, YGEdgeRight, -2*kBleed-8); });
        const auto height = size.height() - kTitleHeight - kStatusHeight;
        return {SkRect::MakeXYWH(kEdge, kTitleHeight, size.width() - trailing - 2*kEdge, height),
                SkRect::MakeXYWH(size.width(), kTitleHeight, 0, height)};
    }
    trailing_             = trailing;
    const float available = size.width() - trailing - 2 * kEdge - kGap;
    maximum_              = std::clamp(available - kMinCanvas, kMinInspector, kMaxInspector);
    const float width     = std::min(preferred_, maximum_);
    const float height    = size.height() - kTitleHeight - kStatusHeight;
    EditLayout([width, trailing](YGNodeRef node) {
        YGNodeStyleSetPosition(node, YGEdgeRight, trailing + kEdge + width - kBleed);
    });
    return {
        SkRect::MakeXYWH(kEdge, kTitleHeight, available - width, height),
        SkRect::MakeXYWH(size.width() - trailing - kEdge - width, kTitleHeight, width, height)};
}

/**
 * @brief Let Yoga coalesce consecutive pointer moves before rebuilding overlays.
 * @param extent Requested size along the active axis.
 */
void WorkspaceDivider::Resize(float extent) {
    const float next = std::clamp(std::round(extent), minimum_, maximum_);
    if (next != Extent()) {
        preferred_ = next;
        LayoutPane();
    }
}

/**
 * @brief Convert local motion back to client points even if layout moved the handle.
 * @param event Local pointer sample.
 * @return True for captured drag, release and cancellation.
 */
bool WorkspaceDivider::OnPointer(const UI::PointerEvent& event) {
    using Type        = UI::PointerEvent::Type;
    using Clock       = std::chrono::steady_clock;
    const auto bounds = GetBounds();
    const auto point  = SkPoint::Make(bounds.left() + event.x_, bounds.top() + event.y_);
    const bool near   = SkPoint::Distance(point, press_) <= 3;
    if (event.type_ == Type::DOWN) {
        initial_         = preferred_;
        const bool reset = near && Clock::now() - click_ < std::chrono::milliseconds(400);
        click_           = {};
        if (reset) {
            preferred_ = DefaultExtent();
            LayoutPane();
            Commit();
            return true;
        }
        press_    = point;
        grab_     = axis_ == PaneAxis::SCENE_HEIGHT ? event.y_ : event.x_;
        moved_    = false;
        dragging_ = true;
        return true;
    }
    if (!dragging_ || event.type_ == Type::SCROLL) {
        return false;
    }
    if (event.type_ != Type::CANCEL) {
        moved_ = moved_ || !near;
        if (moved_ && GetParent()) {
            Resize(
                axis_ == PaneAxis::SCENE_HEIGHT
                    ? point.y() - kTitleHeight - grab_ + kBleed
                    : GetParent()->GetBounds().width() - trailing_ - kEdge - kGap - point.x() +
                          grab_ - kBleed);
        }
    }
    if (event.type_ == Type::UP || event.type_ == Type::CANCEL) {
        if (!moved_ && event.type_ == Type::UP) {
            click_ = Clock::now();
        }
        dragging_ = false;
        if (event.type_ == Type::CANCEL) {
            preferred_ = initial_;
            LayoutPane();
        } else {
            Commit();
        }
    }
    return true;
}

/**
 * @brief Support arrow keys, one-point Shift increments and reset.
 * @param event Focused text command.
 * @return True for a resize command.
 */
bool WorkspaceDivider::OnTextInput(const UI::TextInputEvent& event) {
    if (event.type_ != UI::TextInputEvent::Type::COMMAND) {
        return false;
    }
    const float step     = event.extend_ ? 1 : 8;
    const bool  vertical = axis_ == PaneAxis::SCENE_HEIGHT;
    initial_             = preferred_;
    if (event.command_ == UI::TextCommand::ENTER) {
        preferred_ = DefaultExtent();
        LayoutPane();
    } else if (event.command_ == (vertical ? UI::TextCommand::DOWN : UI::TextCommand::LEFT)) {
        Resize(Extent() + step);
    } else if (event.command_ == (vertical ? UI::TextCommand::UP : UI::TextCommand::RIGHT)) {
        Resize(Extent() - step);
    } else {
        return false;
    }
    Commit();
    return true;
}

/**
 * @brief Preserve the unsqueezed width across transient window constraints.
 */
void WorkspaceDivider::Commit() {
    if (const auto events = events_.lock(); events && preferred_ != initial_) {
        events->Publish(PaneItem{initial_, preferred_, axis_});
    }
}

}
