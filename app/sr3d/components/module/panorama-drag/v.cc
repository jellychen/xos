/**
 * @file v.cc
 * @brief Keep direct manipulation aligned with the panorama's horizontal texture seam.
 */
#include "v.h"
#include "app/sr3d/event/light-preview.h"
#include "app/sr3d/model/panorama.h"
#include "components/ui/backend/key-event.h"
#include "include/core/SkCanvas.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {

/** @brief Keep an authored 360-degree value stable on a complete revolution. */
int Wrap(int angle, int origin) {
    const int wrapped = (angle % 360 + 360) % 360;
    return wrapped == 0 && origin == 360 ? 360 : wrapped;
}
}

/** @brief Retain the committed lighting as the cancellation baseline. */
PanoramaDrag::PanoramaDrag(const Lighting& rig, const Dispatch& send, bool animate)
    : rig_(rig), send_(send), angle_(rig.rotation_), animate_(animate) {
    SetSize("100%", "100%");
    SetAttribute("id", "hdr-open");
    SetAttribute(
        "accessibility-label", Translate("@panoramaDrag") + " · " + Translate("@hdrReplace"));
    SetFocusable(true);
    SetCursorStyle("grab");
}

/** @brief Retain only weak references to sibling views and the window. */
void PanoramaDrag::Connect(UI::ElementGroup& root, const std::shared_ptr<WindowEvents>& events) {
    events_  = events;
    hint_    = root.FindViewById("ibl-gesture");
    caption_ = root.FindViewById("ibl-gesture-caption");
    if (const auto hint = hint_.lock()) {
        hint->SetOpacity(visibility_);
    }
}

/** @brief Animate only the hint and scale, reversing from their current values. */
void PanoramaDrag::Reveal(bool show) {
    if (revealed_ == show) {
        return;
    }
    revealed_ = show;
    from_     = visibility_;
    start_    = Clock::now();
    if (animate_) {
        SetFrameUpdatesEnabled(true);
    } else {
        OnFrame(start_);
    }
}

/** @brief Run an interruptible ease-out with no idle frame requests. */
bool PanoramaDrag::OnFrame(Clock::time_point now) {
    const float t =
        animate_ ? std::clamp(std::chrono::duration<float>(now - start_).count() / .14f, 0.f, 1.f)
                 : 1.f;
    const float v = revealed_ ? 1.f : 0.f;
    visibility_   = v + (from_ - v) * (1.f - t) * (1.f - t) * (1.f - t);
    if (const auto hint = hint_.lock()) {
        hint->SetOpacity(visibility_);
    }
    Invalidate();
    if (t >= 1.f) {
        SetFrameUpdatesEnabled(false);
    }
    return t < 1.f;
}

/** @brief A fixed blue meridian crosses the moving longitude graduations. */
void PanoramaDrag::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (visibility_ <= 0) {
        return;
    }
    SkPaint pen;
    pen.setAntiAlias(true);
    pen.setStyle(SkPaint::kStroke_Style);
    pen.setStrokeWidth(1.f);
    pen.setColor(SkColorSetARGB(int(190 * visibility_), 107, 171, 255));
    canvas.drawRoundRect(bounds.makeInset(.5f, .5f), 6.f, 6.f, pen);
    if (!dragging_) {
        return;
    }
    const float center = bounds.centerX();
    const float y      = bounds.centerY();
    pen.setStyle(SkPaint::kFill_Style);
    pen.setColor(0xc0151619);
    canvas.drawRoundRect(SkRect::MakeXYWH(center - 65, y - 11, 130, 22), 6, 6, pen);
    for (int i = -9; i <= 18; ++i) {
        const float x = (i - (angle_ % 45) / 5.f) * 7.f;
        if (std::abs(x) > 60.f) {
            continue;
        }
        const float height = (i % 9 == 0) ? 11.f : i % 3 == 0 ? 8.f : 4.f;
        pen.setColor(SkColorSetARGB(int(220 - 2.6f * std::abs(x)), 255, 255, 255));
        canvas.drawRect(SkRect::MakeXYWH(center + x, y - height / 2, 1, height), pen);
    }
    pen.setColor(0xff5ea6ff);
    canvas.drawRoundRect(SkRect::MakeXYWH(center - 1, y - 8, 2, 16), 1, 1, pen);
}

/** @brief Update the viewport and the readout through one document-local draft. */
void PanoramaDrag::Preview(int rotation) {
    if (angle_ == rotation) {
        return;
    }
    angle_ = rotation;
    if (auto label = caption_.lock()) {
        label->SetTextContent(std::to_string(angle_) + "°");
    }
    Invalidate();
    if (auto bus = events_.lock()) {
        LightPreview draft{rig_};
        draft.from_panorama_ = true;
        if (rotation != rig_.rotation_) {
            SetLightValue(draft.lighting_, -1, Command::IBL_ROTATION, rotation);
        }
        bus->Publish(draft);
    }
}

/** @brief Release the grab and restore the exact previous orientation. */
void PanoramaDrag::Cancel() {
    pressed_ = dragging_ = false;
    SetCursorStyle("grab");
    Preview(rig_.rotation_);
    if (auto label = caption_.lock()) {
        label->SetTextContent(Translate("@panoramaDrag"));
    }
    Reveal(false);
    Invalidate();
}

/** @brief Wrap longitude without introducing a second change at the seam. */
void PanoramaDrag::Turn(int rotation) {
    const int next = Wrap(rotation, rig_.rotation_);
    if (next != rig_.rotation_) {
        const auto send = send_;
        send(Command::IBL_ROTATION, next);
    } else {
        Cancel();
    }
}

/** @brief Tap to browse or drag horizontally, keeping the image under the pointer. */
bool PanoramaDrag::OnPointer(const UI::PointerEvent& event) {
    using Type = UI::PointerEvent::Type;
    if (!IsEnabled() || event.type_ == Type::SCROLL) {
        return false;
    }
    if (event.type_ == Type::CANCEL) {
        Cancel();
        return true;
    }
    if (event.type_ == Type::DOWN) {
        if (event.button_ != UI::PointerEvent::Button::PRIMARY) {
            return false;
        }
        down_    = {event.x_, event.y_};
        pressed_ = true;
        Reveal(true);
        return true;
    }
    if (!pressed_) {
        Reveal(true);
        return false;
    }
    const float delta = event.x_ - down_.x();
    if (!dragging_ && std::abs(delta) >= 4.f) {
        dragging_ = true;
        SetCursorStyle("grabbing");
        Invalidate();
    }
    if (dragging_) {
        const auto  bounds = GetBounds();
        const auto& map    = *rig_.panorama_;
        const float width  = std::max(
            1.f,
            std::min(
                bounds.width(),
                bounds.height() * map.source_width_ / std::max(1, map.source_height_)));
        const int shift = int(std::round(360.f * delta / width));
        Preview(Wrap(rig_.rotation_ - shift, rig_.rotation_));
    }
    if (event.type_ == Type::UP) {
        pressed_ = false;
        if (dragging_) {
            dragging_ = false;
            SetCursorStyle("grab");
            Invalidate();
            Turn(angle_);
        } else if (std::abs(event.y_ - down_.y()) < 4 && ContainsLocalPoint({event.x_, event.y_})) {
            const auto send = send_;
            send(Command::IBL_LOAD, 0);
        } else {
            Cancel();
        }
    }
    return true;
}

/** @brief Keep the overlay visible for captured samples outside the image. */
void PanoramaDrag::OnPointerLeave() noexcept {
    if (!pressed_) {
        Reveal(false);
    }
}

/** @brief Return an interrupted gesture to its original state. */
void PanoramaDrag::OnFocusChanged(bool focused) {
    if (focused) {
        Reveal(true);
    } else if (pressed_) {
        Cancel();
    } else {
        Reveal(false);
    }
}

/** @brief Consume Escape before canvas navigation. */
bool PanoramaDrag::OnKeyInput(const UI::KeyEvent& key) {
    if (pressed_ && key.pressed_ && (key.symbol_ == 27 || key.symbol_ == 0xff1b)) {
        Cancel();
        return true;
    }
    return false;
}

/** @brief Give keyboard users the same open and rotation actions. */
bool PanoramaDrag::OnTextInput(const UI::TextInputEvent& event) {
    if (event.type_ != UI::TextInputEvent::Type::COMMAND) {
        return false;
    }
    using Key = UI::TextCommand;
    if (pressed_) {
        if (event.command_ == Key::ESCAPE) {
            Cancel();
            return true;
        }
        return false;
    }
    const int step = event.extend_ ? 15 : 1;
    switch (event.command_) {
    case Key::LEFT:  Turn(angle_ + step); return true;
    case Key::RIGHT: Turn(angle_ - step); return true;
    case Key::ENTER: {
        const auto send = send_;
        send(Command::IBL_LOAD, 0);
        return true;
    }
    default: return false;
    }
}
}
