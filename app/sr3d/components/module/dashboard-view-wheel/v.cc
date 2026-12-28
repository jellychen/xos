/**
 * @file v.cc
 * @brief Compose and animate the localized dashboard view wheel.
 */

#include "v.h"
#include "m.h"
#include "../base/state.h"
#include <chrono>
#include "../icon/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "components/ui/backend/key-event.h"
#include "components/ui/backend/pointer-event.h"

#include <algorithm>
#include <iostream>
#include <utility>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Static design geometry in logical points, independent of monitor DPI.
 */
constexpr float kDiameter = 320;
constexpr float kRadius   = kDiameter / 2;
// The parent clips its descendants. Include the offset and the blurred shadow tail.
constexpr float      kShadowInset = 64;
constexpr float      kLayerRadius = kRadius + kShadowInset;
constexpr std::array kIcons =
    {"wheel-top", "wheel-back", "wheel-right", "wheel-bottom", "wheel-front", "wheel-left"};
constexpr std::array kViews = {
    "@viewWheelTop",
    "@viewWheelBack",
    "@viewWheelRight",
    "@viewWheelBottom",
    "@viewWheelFront",
    "@viewWheelLeft"};

/**
 * @brief Direction of each caption from twelve o'clock, clockwise.
 * @param index Sector in the shared axis table.
 * @return Unit vector in screen space.
 */
SkPoint Direction(int index) {
    const float radians = std::numbers::pi_v<float> * index / 3.f;
    return {std::sin(radians), -std::cos(radians)};
}

/**
 * @brief Use one native backdrop pass behind all translucent SVG sectors.
 * @param center Final center in client points.
 * @return A detached declaration, ready to mount above the dashboard.
 */
Node Wheel(SkPoint center) {
    auto backing = At(kShadowInset + 2, kShadowInset + 2, 316, 316)
                       .Radius(158)
                       .Background(Tone("#d409090a", "#ecffffff"))
                       .Attr("backdrop-blur", 15)
                       .Attr(
                           "box-shadow",
                           "0 12px 32px -4px #66000000, 0 3px 7px #33000000, inset 0 0 0 1px "
                           "#29ffffff, inset 0 1px 0 #16ffffff");
    auto dial = At(kShadowInset, kShadowInset, kDiameter, kDiameter)
                    .Children(Icon("wheel-dial", kDiameter).Opacity(CurrentPalette().light_ ? .10f : 1.f));
    for (int i = 0; i < 6; ++i) {
        dial.Children(
            At(0, 0, kDiameter, kDiameter)
                .Id("wheel-active-" + std::to_string(i))
                .Opacity(0)
                .Children(
                    Icon("wheel-active", kDiameter).Opacity(CurrentPalette().light_ ? .24f : 1.f).OnCreate<UI::Element>([i](UI::Element& icon) {
                        icon.SetTransform(SkMatrix::RotateDeg(60.f * i));
                    })));
    }
    for (int i = 0; i < 6; ++i) {
        const auto offset = Direction(i) * 102.f;
        dial.Children(At(kRadius + offset.x() - 47, kRadius + offset.y() - 26, 94, 52)
                          .Id("wheel-title-" + std::to_string(i))
                          .Attr("align-items", "center")
                          .Gap(5)
                          .Children(
                              Icon(kIcons[i], 29),
                              Label(kViews[i], 15, Tone("#f2f2f3", "#242831"), "center").Width(94).Height(18)));
    }
    dial.Children(
        At(109, 109, 102, 102)
            .Id("wheel-hub")
            .Radius(51)
            .Background(Tone("#08ffffff", "#10243d5a"))
            .Attr("box-shadow", "inset 0 0 0 1px #17ffffff")
            .Attr("align-items", "center")
            .Attr("justify-content", "center")
            .Gap(7)
            .Children(
                Label("Q", 15, Tone("#ffffff", "#282d35"), "center")
                    .Width(32)
                    .Height(27)
                    .Radius(7)
                    .Background(Tone("#38383b", "#e0e5ec"))
                    .Attr(
                        "box-shadow",
                        "inset 0 1px 0 #21ffffff, inset 0 0 0 1px #24ffffff, 0 2px 2px #55000000"),
                Label("@viewWheelChoose", 13, Tone("#c0c0c4", "#3e4754"), "center")
                    .Id("wheel-hint")
                    .Width(94)
                    .Height(15)));
    return At(center.x() - kLayerRadius,
              center.y() - kLayerRadius,
              2 * kLayerRadius,
              2 * kLayerRadius)
        .Id("dashboard-view-wheel")
        .Attr("accessibility-label", Translate("@viewWheelChoose"))
        .Children(std::move(backing), std::move(dial));
}

/**
 * @brief Detach the retiring view without retaining its workspace or controller.
 * @param weak Only the original menu may be removed by its completion.
 */
void Remove(const std::weak_ptr<UI::ElementGroup>& weak) {
    if (const auto layer = weak.lock()) {
        if (auto* parent = dynamic_cast<UI::ElementGroup*>(layer->GetParent())) {
            static_cast<void>(parent->RemoveChild(*layer));
        }
    }
}

/**
 * @brief Ease a short fade from its current presentation value.
 * @param node Mounted element.
 * @param opacity Final alpha.
 * @param duration Milliseconds or zero for reduced motion.
 */
void FadeTo(UI::Element& node, float opacity, int duration) {
    if (!duration ||
        !node.Animate().Opacity(opacity).Duration(duration).Ease(UI::Easing::EaseOut()).Play()) {
        node.SetOpacity(opacity);
    }
}

}

/**
 * @brief Retain the document route without holding a sibling module.
 * @param surface Stable host.
 * @param send Window-scoped action publisher.
 */
DashboardViewWheel::DashboardViewWheel(UI::ElementGroup& surface, const Dispatch& send)
    : surface_(surface), send_(send) {
}

DashboardViewWheel::~DashboardViewWheel() {
    hold_timer_.Cancel();
}

/**
 * @brief Drop stale geometry when the workspace is recomposed.
 * @param canvas Allowed presentation bounds.
 * @param animate Native motion preference.
 */
void DashboardViewWheel::Present(const SkRect& canvas, bool animate) {
    if (canvas.isEmpty() || canvas_ != canvas) {
        hold_timer_.Cancel();
        tap_pending_ = held_ = false;
    }
    if (active_ || canvas_ != canvas) {
        active_ = false;
        static_cast<void>(transition_.Cancel());
        Remove(layer_);
        layer_.reset();
    }
    canvas_  = canvas;
    animate_ = animate;
}

/**
 * @brief Route pointer movement while the shortcut is held.
 * @param phase Window event stage.
 * @param event Window-local input packet.
 */
void DashboardViewWheel::Pointer(UI::Window::PointerPhase phase, const UI::PointerEvent& event) {
    using Type = UI::PointerEvent::Type;
    if (phase == UI::Window::PointerPhase::LEAVE) {
        pointer_ = {};
        Cancel();
        return;
    }
    if (event.type_ == Type::CANCEL) {
        Cancel();
        return;
    }
    if (event.UpdatesPointerPosition()) {
        pointer_ = {event.x_, event.y_};
    }
    if (event.type_ == Type::DOWN || event.type_ == Type::UP) {
        hold_timer_.Cancel();
        dragging_ = event.type_ == Type::DOWN;
        tap_pending_ = held_ = false;
        Close(false);
    } else if ((active_ || tap_pending_) && event.type_ == Type::MOVE) {
        if (awaiting_motion_ && (pointer_ - press_).length() < 4.f) {
            return;
        }
        if (tap_pending_) {
            hold_timer_.Cancel();
            tap_pending_ = false;
            Open();
        }
        awaiting_motion_ = false;
        const auto delta = pointer_ - center_;
        Highlight(WheelSector(delta.x() / scale_, delta.y() / scale_, sector_));
    }
}

/**
 * @brief Releasing Q commits exactly once. Escape keeps the repeat latch until key-up.
 * @param key Native shortcut in the current keyboard layout.
 * @param tapRunner Optional document runner for edit-mode tap selection.
 * @return True for a consumed shortcut.
 */
bool DashboardViewWheel::HandleKey(
    const UI::KeyEvent& key, const Common::SequencedTaskRunner* tapRunner) {
    if (key.symbol_ != 'Q' && key.symbol_ != 'q') {
        if (tap_pending_ && key.pressed_) {
            hold_timer_.Cancel();
            tap_pending_ = false;
            return key.symbol_ == 27 || key.symbol_ == 0xff1b;
        }
        if (active_ && key.pressed_ && (key.symbol_ == 27 || key.symbol_ == 0xff1b)) {
            Close(false);
            return true;
        }
        return active_ && key.pressed_ && !key.super_ && !key.control_ && !key.alt_;
    }
    if (held_) {
        if (!key.pressed_) {
            held_ = false;
            hold_timer_.Cancel();
            if (std::exchange(tap_pending_, false)) {
                if (tapRunner) {
                    send_(Command::TOOL, static_cast<int>(ViewportTool::SELECT));
                }
            } else {
                Close(true);
            }
        }
        return true;
    }
    if (!key.pressed_ || key.control_ || key.super_ || key.alt_ || canvas_.isEmpty() || dragging_) {
        return false;
    }
    held_            = true;
    press_           = pointer_;
    awaiting_motion_ = true;
    if (tapRunner && !key.shift_) {
        const auto due = Common::Deadline::Clock::now() + std::chrono::milliseconds(180);
        hold_timer_ = tapRunner->TryPostCancelableAt(Common::TaskQueue::Task([this] {
            if (held_ && std::exchange(tap_pending_, false)) {
                Open();
            }
        }), due);
        if (hold_timer_) {
            tap_pending_ = true;
            return true;
        }
    }
    Open();
    return true;
}

/**
 * @brief Release all input latches without dispatching a view command.
 */
void DashboardViewWheel::Cancel() {
    hold_timer_.Cancel();
    tap_pending_ = held_ = dragging_ = false;
    Close(false);
}

/**
 * @brief Fit to the nearest usable center. Reverse a short exit in place.
 */
void DashboardViewWheel::Open() {
    const auto point    = canvas_.contains(press_.x(), press_.y())
                              ? press_
                              : SkPoint::Make(canvas_.centerX(), canvas_.centerY());
    scale_              = std::min({2.f / 3.f, canvas_.width() / 330.f, canvas_.height() / 330.f});
    const float   inset = kLayerRadius * scale_;
    const auto    roomX = std::max(0.f, canvas_.width() * .5f - inset);
    const auto    roomY = std::max(0.f, canvas_.height() * .5f - inset);
    const SkPoint next  = {
        std::clamp(point.x(), canvas_.centerX() - roomX, canvas_.centerX() + roomX),
        std::clamp(point.y(), canvas_.centerY() - roomY, canvas_.centerY() + roomY)};
    static_cast<void>(transition_.Cancel());
    auto       layer   = layer_.lock();
    const bool reverse = layer && layer->GetParent() && (next - center_).length() < 5;
    if (!reverse) {
        Remove(layer_);
        center_ = next;
        std::string error;
        layer =
            std::dynamic_pointer_cast<UI::ElementGroup>(UI::BuildLayout(Wheel(center_), {}, error));
        if (!layer || !surface_.AddChild(layer)) {
            std::cerr << "Sr3D view wheel: " << error << '\n';
            return;
        }
        layer_ = layer;
        layer->SetZIndex(1000);
        layer->SetTransform(SkMatrix::Scale(scale_ * .866f, scale_ * .866f));
        layer->SetOpacity(0);
        sector_ = -1;
    }
    active_ = true;
    Highlight(-1);
    if (animate_) {
        const auto ease = UI::Easing::CubicBezier(.18, .78, .18, 1).value_or(UI::Easing::EaseOut());
        if (!reverse) {
            for (int i = 0; i < 6; ++i) {
                const auto title = layer->FindViewById("wheel-title-" + std::to_string(i));
                const auto start = Direction(i) * -6.f;
                title->SetOpacity(0);
                title->SetTransform(SkMatrix::Translate(start.x(), start.y()));
                if (!title->Animate()
                         .Move(0, 0)
                         .Opacity(1)
                         .Delay(22)
                         .Duration(156)
                         .Ease(ease)
                         .Play()) {
                    title->SetOpacity(1);
                    title->SetTransform(SkMatrix::I());
                }
            }
        }
        transition_ = layer->Animate()
                          .Opacity(1)
                          .Scale(scale_)
                          .Duration(reverse ? 148 : 195)
                          .Ease(ease)
                          .Play();
    }
    if (!transition_) {
        layer->SetOpacity(1);
        layer->SetTransform(SkMatrix::Scale(scale_, scale_));
    }
}

/**
 * @brief Crossfade only the changing sectors.
 * @param sector New sector or -1.
 */
void DashboardViewWheel::Highlight(int sector) {
    const auto layer = layer_.lock();
    if (!layer || sector == sector_) {
        return;
    }
    for (const int index : {sector_, sector}) {
        if (index < 0) {
            continue;
        }
        const bool selected = index == sector;
        const auto overlay  = layer->FindViewById("wheel-active-" + std::to_string(index));
        FadeTo(*overlay, selected ? 1 : 0, animate_ ? (selected ? 98 : 86) : 0);
    }
    sector_ = sector;
    layer->FindViewById("wheel-hint")
        ->SetTextContent(Translate(sector < 0 ? "@viewWheelChoose" : "@viewWheelRelease"));
}

/**
 * @brief Retire the menu while the independent camera transition starts.
 * @param confirm Whether to submit a selected axis.
 */
void DashboardViewWheel::Close(bool confirm) {
    if (!active_) {
        return;
    }
    active_ = false;
    static_cast<void>(transition_.Cancel());
    if (const auto layer = layer_.lock(); layer && animate_) {
        const auto ease = UI::Easing::CubicBezier(.32, 0, .35, 1).value_or(UI::Easing::EaseOut());
        transition_     = layer->Animate()
                          .Opacity(0)
                          .Scale(layer->GetTransform().getScaleX() * .926f)
                          .Duration(126)
                          .Ease(ease)
                          .OnComplete([weak = layer_] { Remove(weak); })
                          .Play();
    }
    if (!transition_) {
        Remove(layer_);
    }
    if (confirm && sector_ >= 0) {
        send_(Command::VIEW_DIRECTION, kWheelAxes[sector_]);
    }
}

}
