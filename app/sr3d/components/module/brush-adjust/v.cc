/**
 * @file v.cc
 * @brief Adjust sculpt parameters without leaving the mesh.
 */
#include "v.h"
#include "components/ui/backend/key-event.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "app/sr3d/event/brush-preview.h"
#include "include/core/SkCanvas.h"

#include <charconv>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Width and height of the floating value readout in logical pixels.
 */
constexpr float kWidth  = 164;
constexpr float kHeight = 34;

}

/**
 * @brief Create an initially hidden overlay.
 * @param events Window-local publisher.
 */
BrushAdjust::BrushAdjust(const std::shared_ptr<WindowEvents>& events)
    : events_(events), send_(ActionPublisher(events)) {
    SetSize("100%", "100%");
    SetAttribute("position", "absolute");
    SetAttribute("left", "0");
    SetAttribute("top", "0");
    SetZIndex(1100);
    SetCursorStyle("col-resize");
    SetAuxiliaryDragEnabled(true);
    SetPointerHandler([this](const UI::PointerEvent& event) {
        /*
         * Consume both the press and its release in the overlay. Never stamp through it.
         */
        if (event.type_ == UI::PointerEvent::Type::UP && bubble_) {
            if (event.button_ == UI::PointerEvent::Button::SECONDARY) {
                Cancel();
            } else if (event.button_ == UI::PointerEvent::Button::PRIMARY) {
                Finish(true);
            }
        }
        return true;
    });
    SetVisible(false);
}

/**
 * @brief Observe native pointer coordinates without taking ordinary brush input.
 * @param phase Pointer boundary notification.
 * @param event Window coordinates before dispatch to child controls.
 */
void BrushAdjust::Pointer(UI::Window::PointerPhase phase, const UI::PointerEvent& event) {
    using Type = UI::PointerEvent::Type;
    if (phase == UI::Window::PointerPhase::LEAVE || event.type_ == Type::CANCEL) {
        pointer_  = {};
        dragging_ = false;
        Cancel();
        return;
    }
    const float previous = pointer_.x();
    if (event.UpdatesPointerPosition()) {
        pointer_ = {event.x_, event.y_};
    }
    if (event.type_ == Type::DOWN || event.type_ == Type::UP) {
        dragging_ = event.type_ == Type::DOWN;
    }
    if (bubble_ && event.type_ == Type::MOVE) {
        const int next = motion_.Move(pointer_.x(), pointer_.x() - previous, strength_, fine_);
        if (motion_.Moved()) {
            digits_.clear();
        }
        if (next != value_) {
            value_ = next;
            Preview();
        }
    }
}

/**
 * @brief Start one preview at the most recent canvas position.
 * @param canvas Drawable area below the mode toolbar.
 * @param radius Current radius in logical pixels.
 * @param strength Current strength in percent.
 * @param editStrength Adjust strength instead of radius.
 * @param animate Whether motion is enabled.
 */
void BrushAdjust::Begin(SkRect canvas, int radius, int strength, bool editStrength, bool animate) {
    if (dragging_ || held_ || bubble_ || !canvas.contains(pointer_.x(), pointer_.y())) {
        return;
    }
    if (canvas.width() < kWidth + 24 || canvas.height() < kHeight + 24) {
        return;
    }
    canvas_   = canvas;
    anchor_   = pointer_;
    strength_ = editStrength;
    radius_   = radius;
    fine_     = false;
    digits_.clear();
    initial_ = value_ = strength_ ? strength : radius;
    motion_.Anchor(initial_, pointer_.x());
    auto card = At(0, 0, kWidth, kHeight)
                    .Background(Tone("#ef151517", "#eef0f1f4"))
                    .Radius(9)
                    .PaddingHorizontal(11)
                    .Attr("justify-content", "center")
                    .Attr("box-shadow", "inset 0 1px 0 #32ffffff")
                    .Children(Row(7).Children(
                        Icon(strength_ ? "brush-strength" : "brush-radius", 16),
                        Label(strength_ ? "@strength" : "@radius", kBodySize)
                            .Attr("text-vertical-align", "ink-center"),
                        Space(),
                        Label("", kBodySize, Tone("#a9d1ff", "#155eb4"), "right")
                            .Id("brush-readout")
                            .Width(52)
                            .Attr("text-vertical-align", "ink-center")));
    std::string error;
    bubble_ = UI::BuildLayout(card, {}, error);
    if (!bubble_) {
        return;
    }
    if (!AddChild(bubble_)) {
        bubble_.reset();
        return;
    }
    caption_ = FindViewById("brush-readout");
    held_    = true;
    SetVisible(true);
    Preview();
    if (animate) {
        bubble_->SetOpacity(.65f);
        if (!bubble_->Animate().Opacity(1).Duration(105).Ease(UI::Easing::EaseOut()).Play()) {
            bubble_->SetOpacity(1);
        }
    }
}

/**
 * @brief Repaint only the overlay and the corresponding numeric control.
 */
void BrushAdjust::Preview() {
    if (bubble_) {
        /*
         * Leave the brush strip and the bottom projection controls unobstructed.
         */
        const float x = std::clamp(
            anchor_.x() - kWidth / 2,
            canvas_.left() + std::min(72.f, canvas_.width() - kWidth - 12),
            canvas_.right() - kWidth - 12);
        const float gap = (strength_ ? std::max(radius_, 34) + 5 : value_) + 13.f;
        const float y   = std::clamp(
            anchor_.y() > canvas_.centerY() ? anchor_.y() - gap - kHeight : anchor_.y() + gap,
            canvas_.top() + 12,
            canvas_.bottom() - kHeight - 12);
        bubble_->SetTransform(SkMatrix::Translate(x, y));
    }
    if (caption_) {
        caption_->SetTextContent(std::to_string(value_) + (strength_ ? " %" : " px"));
    }
    if (auto bus = events_.lock()) {
        bus->Publish(BrushPreview{
            strength_ ? Command::BRUSH_STRENGTH : Command::BRUSH_RADIUS,
            value_,
            bool(bubble_),
            pointer_.x() - canvas_.left(),
            pointer_.y() - canvas_.top()});
    }
    Invalidate();
}

/**
 * @brief Handle numeric entry, fine motion, confirmation and cancellation.
 * @param key Native shortcut.
 * @return True while the adjustment owns keyboard input.
 */
bool BrushAdjust::HandleKey(const UI::KeyEvent& key) {
    const auto symbol = key.symbol_;
    if ((symbol == 'f' || symbol == 'F') && (held_ || bubble_)) {
        /*
         * A tap leaves the dial active for pen users. A held drag commits
         * on release. Suppress key repeat even after a click dismissed it.
         */
        if (!key.pressed_) {
            held_ = false;
            if (motion_.Moved()) {
                Finish(true);
            }
        } else if (!held_) {
            held_ = true;
            Finish(true);
        }
        return true;
    }
    if (!bubble_) {
        return false;
    }
    if (symbol == 0xffe1 || symbol == 0xffe2) {
        fine_ = key.pressed_;
        return true;
    }
    if (!key.pressed_) {
        return true;
    }
    if (symbol == 27 || symbol == 0xff1b) {
        Cancel();
    } else if (symbol == 13 || symbol == 0xff0d || symbol == 0xff8d) {
        Finish(true);
    } else {
        /*
         * Both ranges fit three digits. Keep the raw input separate so
         * Backspace can recover from an out-of-range entry.
         */
        /*
         * Rebase on every key, even at a limit. Reversing direction must
         * take effect immediately without replaying the previous drag.
         */
        int next = value_;
        if (const int step = BrushAdjustment::Step(symbol)) {
            next += step;
            digits_.clear();
        } else {
            const auto digit =
                symbol >= 0xffb0 && symbol <= 0xffb9 ? symbol - 0xffb0 + '0' : symbol;
            if (digit >= '0' && digit <= '9' && digits_.size() < 3) {
                digits_ += static_cast<char>(digit);
            } else if ((symbol == 8 || symbol == 0xff08 || symbol == 127) && !digits_.empty()) {
                digits_.pop_back();
            } else {
                return true;
            }
            next = initial_;
            if (!digits_.empty()) {
                std::from_chars(digits_.data(), digits_.data() + digits_.size(), next);
            }
        }
        value_ = std::clamp(next, strength_ ? 0 : 1, strength_ ? 100 : 180);
        motion_.Anchor(value_, pointer_.x());
        Preview();
    }
    return true;
}

/**
 * @brief Discard a preview when its canvas or owner changes.
 * @param lostFocus Reset held keys and buttons on focus loss.
 */
void BrushAdjust::Cancel(bool lostFocus) {
    if (lostFocus) {
        held_ = dragging_ = false;
        pointer_          = {};
    }
    Finish(false);
}

/**
 * @brief Dismiss before dispatch to allow synchronous workspace replacement.
 * @param commit Publish a changed value to the document.
 */
void BrushAdjust::Finish(bool commit) {
    if (!bubble_) {
        return;
    }
    SetVisible(false);
    static_cast<void>(RemoveChild(*bubble_));
    bubble_.reset();
    caption_.reset();

    /*
     * Release the viewport even on a tap with no change. Dispatch last because
     * the command can synchronously replace the workspace.
     */
    if (!commit) {
        value_ = initial_;
    }
    Preview();
    if (value_ != initial_) {
        send_(strength_ ? Command::BRUSH_STRENGTH : Command::BRUSH_RADIUS, value_);
    }
}

/**
 * @brief Draw the actual brush footprint and an optional strength dial.
 * @param canvas Window drawing context.
 * @param bounds Overlay bounds.
 */
void BrushAdjust::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    static_cast<void>(bounds);
    if (!bubble_) {
        return;
    }
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.clipRect(canvas_);
    const float radius = strength_ ? radius_ : value_;
    SkPaint     pen;
    pen.setAntiAlias(true);
    pen.setColor(0x152973d6);
    canvas.drawCircle(anchor_, radius, pen);
    pen.setStyle(SkPaint::kStroke_Style);
    pen.setStrokeWidth(2.5f);
    pen.setColor(0x8c000000);
    canvas.drawCircle(anchor_, radius, pen);
    pen.setStrokeWidth(1.25f);
    pen.setColor(0xff99cdff);
    canvas.drawCircle(anchor_, radius, pen);
    pen.setColor(0x7399cdff);
    canvas.drawCircle(anchor_, radius * .42f, pen);
    if (strength_) {
        const float outer = std::max(radius, 34.f) + 5;
        pen.setStrokeWidth(3);
        pen.setColor(0x80111114);
        canvas.drawCircle(anchor_, outer, pen);
        pen.setColor(0xff4192ff);
        pen.setStrokeCap(SkPaint::kRound_Cap);
        canvas.drawArc(
            SkRect::MakeLTRB(
                anchor_.x() - outer, anchor_.y() - outer, anchor_.x() + outer, anchor_.y() + outer),
            -90,
            value_ * 3.6f,
            false,
            pen);
    }
    pen.setStyle(SkPaint::kFill_Style);
    pen.setColor(0xffffffff);
    canvas.drawCircle(anchor_, 1.8f, pen);
}

}
