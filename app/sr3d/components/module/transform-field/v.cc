/**
 * @file v.cc
 * @brief Present compact, reversible transform scrubbing with one editable value per axis.
 */

#include "v.h"
#include "app/sr3d/event/primitive.h"
#include "m.h"
#include "../label/v.h"
#include "common/format/format.h"
#include "components/ui/backend/key-event.h"

#include <algorithm>
#include <cmath>
#include "include/core/SkCanvas.h"
#include <stdexcept>

namespace XOS::Sr3d::Detail {
namespace {

using Phase    = TransformChanged::Phase;
using Property = TransformEdit::Property;

/**
 * @brief Format the passive value separately from the editable decimal text.
 * @param value Number received from the selected object.
 * @param property Row determining precision and units.
 * @return Compact, locale-independent readout.
 */
std::string Caption(float value, Property property) {
    if (value > 0 && value < .0005f &&
        (property == Property::SCALE || property == Property::SIZE)) {
        return Common::Format("{:.3g}", value);
    }
    const bool scale  = property == Property::SCALE;
    auto       result = Common::Format("{:.3f}", std::abs(value) < .0005f ? 0.f : value);
    const auto end    = result.find('.') + (scale ? 3 : 1);
    while (result.size() > end && result.back() == '0') {
        result.pop_back();
    }
    if (result.ends_with('.')) {
        result.pop_back();
    }
    if (property == Property::ROTATION) {
        result += "°";
    }
    return result;
}

/**
 * @brief Preserve float precision in the native editor without exposing a degree symbol.
 * @param value Current coordinate.
 * @return The shortest decimal representation that reads back to the same value.
 */
std::string Decimal(float value) {
    std::array<char, 64> buffer{};
    const auto           result = std::to_chars(
        buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::fixed);
    return {buffer.data(), result.ptr};
}

}

/**
 * @brief Keep both text and readout controls within a single compact surface.
 * @param id Stable axis identifier.
 * @param name Localized row and axis.
 */
TransformField::TransformField(Key id, Key name) {
    SetAttribute("id", id);
    SetAttribute("accessibility-label", name);
    SetSize("100%", "100%");
    SetAttribute("corner-radius", "6");
    SetAttribute("background", Tone("#2e2e31", "#eef0f3"));
    SetAttribute("hover-background", Tone("#404145", "#e3e8ef"));
    SetAttribute("selected-background", kSelected);
    SetAttribute("pressed-background", kSelected);
    SetAttribute("selected-border-color", Tone("#4084c0ff", "#701964c6"));
    SetAttribute("focus-background", Tone("#243b59", "#dee9f9"));
    SetAttribute("border-width", "0.5");
    SetAttribute("border-color", Tone("#12ffffff", "#10243d5a"));
    SetAttribute("box-shadow", "inset 0 1px 0 #24000000");
    SetAttribute("hover-border-color", Tone("#34ffffff", "#45213751"));
    SetAttribute("focus-border-color", Tone("#bbffffff", "#1964c6"));
    SetAttribute("transition", "desktop");
    SetAttribute("disabled-opacity", ".62");
    SetCursorStyle("col-resize");
    SetFocusable(true);
    std::string error;
    caption_ = UI::BuildLayout(
        Label("—", kBodySize, Tone("#f5f5f6", "#242831"), "center").Attr("text-vertical-align","ink-center").Width("100%").Height("100%"), {}, error);
    auto input = Build::Input("")
                     .Id(std::string(id) + "-editor")
                     .Attr("accessibility-label", name)
                     .Attr("input-type", "number")
                     .Attr("max-length", 64)
                     .Attr("text-color", Tone("#ffffff", "#212733"))
                     .Attr("accent-color", Tone("#66aaff", "#155eb4"))
                     .Attr("outline-width", .5f)
                     .FontSize(kBodySize)
                     .Radius(5)
                     .Background(Tone("#171a20", "#ffffff"))
                     .Attr("focus-background", Tone("#171a20", "#ffffff"))
                     .Width("100%")
                     .Height("100%");
    editor_ = std::dynamic_pointer_cast<UI::TextField>(UI::BuildLayout(input, {}, error));
    if (!caption_ || !editor_ || !AddChild(caption_) || !AddChild(editor_)) {
        throw std::runtime_error("Sr3D numeric input: " + error);
    }
    editor_->SetVisible(false);
    SetEnabled(false);
}

/**
 * @brief Route callbacks through a weak field for safe layout replacement.
 * @param events Scoped channel.
 * @param property Row of this field.
 * @param axis Coordinate index or generator parameter slot.
 * @param generator Selected generator index or a negative sentinel.
 */
void TransformField::Bind(
    const std::shared_ptr<WindowEvents>& events,
    Property                             property,
    int                                  axis,
    int                                  generator) {
    generator_ = generator;
    events_    = events;
    property_  = property;
    axis_      = axis;
    const std::weak_ptr<TransformField> weak =
        std::static_pointer_cast<TransformField>(shared_from_this());
    editor_->SetOnTextChanged([weak](UI::TextField&) {
        if (const auto field = weak.lock()) {
            field->PreviewText();
        }
    });
    editor_->AddEventListener("blur", [weak](UI::ViewEvent&) {
        if (const auto field = weak.lock()) {
            field->EndText(true, false);
        }
    });
    editor_->AddEventListener("key-command", [weak](UI::ViewEvent& event) {
        const auto command = std::get_if<UI::TextCommand>(&event.GetValue());
        const auto field   = weak.lock();
        if (!command || !field || field->editor_->HasMarkedText()) {
            return;
        }
        using Command = UI::TextCommand;
        if (*command == Command::ESCAPE || *command == Command::ENTER) {
            event.PreventDefault();
            if (*command == Command::ENTER && !field->valid_) {
                return;
            }
            field->EndText(*command == Command::ENTER, true);
        } else if (*command == Command::UP || *command == Command::DOWN) {
            event.PreventDefault();
            const auto step  = field->property_ == Property::SCALE ? .01f : 1.f;
            const auto value = field->value_ + (*command == Command::UP ? step : -step);
            if ((field->property_ == Property::SIZE || field->property_ == Property::SCALE) &&
                value <= 0) {
                return;
            }
            /*
             * Bounded fields store integer ticks, while the editor and PreviewText exchange
             * display units. Convert once so a lens step from 50.00 becomes 50.01.
             */
            const auto number = Decimal(field->DisplayValue(value));
            static_cast<void>(field->editor_->SetText(number));
            field->editor_->SetSelection(0, number.size());
            field->PreviewText();
        }
    });
}

/**
 * @brief Reflect authoritative state while preserving text selection and partial input.
 * @param value Current scalar.
 * @param selected Whether a mesh is selected.
 * @param locked Whether editing is disabled.
 */
void TransformField::Present(float value, bool selected, bool locked) {
    const bool available = selected && !locked && (property_ != Property::SIZE || value > 0);
    if (value == value_ && selected == selected_ && available == IsEnabled()) {
        return;
    }
    selected_          = selected;
    value_             = value;
    const auto caption = !selected         ? std::string("—")
                         : divisor_ == 100 ? Common::Format("{:.2f}", value / divisor_) + unit_
                         : divisor_ == 10  ? Common::Format("{:.1f}", value / divisor_) + unit_
                                           : Caption(DisplayValue(value), property_) + unit_;
    caption_->SetTextContent(caption);
    if (integer_) {
        Invalidate();
    }
    caption_->SetAttribute("font-size", caption.size() > 8 ? "11" : "12");
    if (available != IsEnabled()) {
        SetEnabled(available);
        SetCursorStyle(available ? "col-resize" : "default");
    }
}

/**
 * @brief Reuse the same gesture boundaries for topology distances.
 * @param value Stored value in millimeters.
 * @param commit Owning window dispatcher.
 */
void TransformField::BindScalar(float value, std::function<void(float)> commit) {
    Bind({}, Property::POSITION, 0);
    scalar_    = std::move(commit);
    committed_ = value;
    Present(value, true, false);
}

void TransformField::BindInteger(
    int                        value,
    int                        minimum,
    int                        maximum,
    std::string                unit,
    std::function<void(float)> commit,
    int                        divisor) {
    divisor_ = divisor == 10 || divisor == 100 ? divisor : 1;
    integer_ = true;
    caption_->SetAttribute("text-vertical-align", "ink-center");
    SetAttribute("clip-to-outline", "true");
    SetAttribute("corner-radius", "5");
    SetAttribute("background", Tone("#303034", "#eef0f3"));
    SetAttribute("selected-background", Tone("#393c40", "#dde2e9"));
    SetAttribute("pressed-background", Tone("#393c40", "#dde2e9"));
    SetAttribute("focus-background", Tone("#36393e", "#dde2e9"));
    SetAttribute("border-color", Tone("#12ffffff", "#10243d5a"));
    SetAttribute("box-shadow", "inset 0 1px 0 #1c000000");
    minimum_ = minimum;
    maximum_ = maximum;
    unit_    = std::move(unit);
    BindScalar(value, std::move(commit));
}

void TransformField::BindStops(
    int value, std::span<const float> stops, std::string unit, std::function<void(float)> commit) {
    if (stops.empty()) {
        return;
    }
    stops_.assign(stops.begin(), stops.end());
    BindInteger(value, 0, int(stops_.size()) - 1, std::move(unit), std::move(commit));
}

float TransformField::DisplayValue(float value) const {
    if (stops_.empty()) {
        return value / divisor_;
    }
    return stops_[std::clamp(int(std::round(value)), 0, int(stops_.size()) - 1)];
}

void TransformField::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (!integer_ || editing_ || maximum_ <= minimum_ || value_ <= minimum_) {
        return;
    }
    const auto fraction = std::clamp((value_ - minimum_) / (maximum_ - minimum_), 0.f, 1.f);
    const auto width    = bounds.width() * fraction;
    SkPaint    paint;
    const auto hover = GetStates().Has(UI::ElementState::HOVER);
    // Match the action buttons in every enabled pointer state.
    paint.setColor(
        !IsEnabled() ? PaintTone(0xff444448, 0xffd5dbe2)
        : dragging_  ? PaintTone(kBluePressedFill, 0xffa4caff)
        : hover      ? PaintTone(kBlueHoverFill, 0xffb3d4ff)
                     : PaintTone(kBlueFill, 0xffc2dcff));
    canvas.drawRect(SkRect::MakeWH(width, bounds.height()), paint);
    if (!IsEnabled()) {
        return;
    }
    paint.setColor(0x1affffff);
    canvas.drawRect(SkRect::MakeWH(width, 1), paint);
    if (fraction < 1.f) {
        paint.setColor(dragging_ || hover ? PaintTone(0xff8bc2ff, 0xff175fbd)
                                          : PaintTone(0xd65999ef, 0xff4d8fde));
        canvas.drawRect(SkRect::MakeXYWH(width - 1, 0, 1, bounds.height()), paint);
    }
}

/**
 * @brief Send one edit without publishing a renderer snapshot from the UI.
 * @param phase Gesture boundary or preview.
 * @param value New value in inspector units.
 */
void TransformField::Send(Phase phase, float value) {
    if (scalar_) {
        const auto previous = value_;
        if (phase == Phase::PREVIEW) {
            Present(
                std::clamp(integer_ ? std::round(value) : value, minimum_, maximum_), true, false);
        } else if (phase == Phase::CANCEL) {
            Present(committed_, true, false);
        } else if (phase == Phase::COMMIT && value_ != committed_) {
            committed_        = value_;
            const auto commit = scalar_;
            commit(committed_);
            return;
        }
        if (preview_ && previous != value_) {
            preview_(value_ == committed_ ? std::nullopt : std::optional<int>(int(value_)));
        }
        return;
    }
    if (const auto events = events_.lock()) {
        if (generator_ >= 0) {
            events->Publish(PrimitiveEdit{generator_, axis_, phase, value});
        } else {
            events->Publish(TransformEdit{property_, axis_, phase, value});
        }
    }
}

/**
 * @brief Replace the caption with a native single-line numeric editor.
 */
void TransformField::BeginText() {
    if (editing_ || !IsEnabled()) {
        return;
    }
    const auto number = Decimal(DisplayValue(value_));
    editor_->SetAttribute("font-size", number.size() > 8 ? "10" : "12");
    static_cast<void>(editor_->SetText(number));
    editor_->SetSelection(number.size(), 0);
    valid_ = true;
    editor_->SetAttribute("accent-color", Tone("#66aaff", "#155eb4"));
    editing_ = true;
    Highlight(true, true);
    SetFocusable(false);
    caption_->SetVisible(false);
    editor_->SetVisible(true);
    if (!editor_->RequestFocus()) {
        EndText(false, false);
    }
}

/**
 * @brief Keep intermediate drafts out of the render path.
 */
void TransformField::PreviewText() {
    if (!editing_) {
        return;
    }
    const auto value = ParseTransform(property_, editor_->GetText());
    valid_           = value.has_value();
    float tick       = value.value_or(0.f) * divisor_;
    if (unsigned_magnitude_ && tick > 0) tick = -tick;
    if (valid_ && !stops_.empty()) {
        const auto stop = std::find(stops_.begin(), stops_.end(), *value);
        valid_          = stop != stops_.end();
        tick            = static_cast<float>(stop - stops_.begin());
    }
    editor_->SetAttribute("accent-color", valid_ ? Tone("#66aaff", "#155eb4") : Tone("#ed9966", "#9a4705"));
    if (valid_) {
        Send(Phase::PREVIEW, tick);
    }
}

/**
 * @brief Close the native editor without recursively starting another session.
 * @param commit Submit a complete draft when true.
 * @param restore Restore the field's focus for keyboard stepping.
 */
void TransformField::EndText(bool commit, bool restore) {
    if (!editing_) {
        return;
    }
    editing_ = false;
    Highlight(true, false);
    SetFocusable(true);
    caption_->SetVisible(true);
    if (restore) {
        restoring_ = true;
        RequestFocus();
        restoring_ = false;
    }
    editor_->SetVisible(false);
    Send(commit && valid_ ? Phase::COMMIT : Phase::CANCEL);
}

/**
 * @brief Keyboard traversal opens the native editor immediately.
 * @param focused Whether the readout received focus.
 */
void TransformField::OnFocusChanged(bool focused) {
    if (focused && !restoring_ && !HasPointerFocus()) {
        BeginText();
    }
    if (!focused && pressed_) {
        EndDrag(false);
    }
}

/**
 * @brief Clear capture with a single commit or rollback.
 * @param commit Whether to accept the current gesture.
 */
void TransformField::EndDrag(bool commit) {
    pressed_ = false;
    if (!dragging_) {
        return;
    }
    dragging_ = false;
    Highlight(true, false);
    SetAttribute("focus-background", integer_ ? Tone("#36393e", "#dde2e9") : Tone("#243b59", "#dee9f9"));
    SetVisualState(UI::ElementState::SELECTED, false);
    if (scrub_) {
        if (commit) committed_ = value_;
        else Present(committed_, true, false);
        auto finish = scrub_;
        finish(committed_, true);
        return;
    }
    Send(commit ? Phase::COMMIT : Phase::CANCEL);
}

/**
 * @brief Publish generator focus without sending any model edit.
 * @param editing True when a captured gesture owns the guide.
 * @param active True when entering a field.
 */
void TransformField::Highlight(bool editing, bool active) {
    if (generator_ < 0 || (!editing && hovering_ == active)) {
        return;
    }
    if (!editing) {
        hovering_ = active;
    }
    if (auto events = events_.lock()) {
        events->Publish(PrimitiveHighlight{generator_, axis_, editing, active});
    }
}

/**
 * @brief Drop hover without interrupting a captured input.
 */
void TransformField::OnPointerLeave() noexcept {
    Highlight(false, false);
}

/**
 * @brief Scrub in screen points. A three-point threshold preserves easy clicks.
 * @param event Local pointer sample.
 * @return True for the captured primary gesture.
 */
bool TransformField::OnPointer(const UI::PointerEvent& event) {
    using Type = UI::PointerEvent::Type;
    if (event.type_ == Type::DOWN || (event.type_ == Type::MOVE && !pressed_)) {
        Highlight(false, true);
    }
    if (event.type_ == Type::DOWN && event.button_ == UI::PointerEvent::Button::PRIMARY &&
        !editing_) {
        pressed_    = true;
        last_x_     = event.x_;
        drag_value_ = value_;
        scrub_bound_ = 0;
        return true;
    }
    if (!pressed_) {
        return false;
    }
    if (event.type_ == Type::CANCEL) {
        EndDrag(false);
        return true;
    }
    if (event.type_ != Type::MOVE && event.type_ != Type::UP) {
        return false;
    }
    const float delta = event.x_ - last_x_;
    if (!dragging_ && std::abs(delta) >= 3) {
        dragging_ = true;
        Highlight(true, true);
        SetAttribute("focus-background", integer_ ? Tone("#393c40", "#dde2e9") : kSelected);
        SetVisualState(UI::ElementState::SELECTED, true);
    }
    if (dragging_ && delta != 0) {
        last_x_ = event.x_;
        if (scrub_bound_ && delta * scrub_bound_ > 0) {
            // Ignore travel beyond a solved limit, including a final release sample.
            if (event.type_ == Type::UP) EndDrag(true);
            return true;
        }
        scrub_bound_ = 0;
        const auto step = (maximum_ - minimum_) / std::max(1.f, GetBounds().width());
        const double rate = scrub_ ? scalar_step_ : step;
        drag_value_ += delta * (integer_ || scrub_ ? rate * (event.extend_selection_ ? .1 : 1.)
                                                  : TransformStep(property_, event.extend_selection_));
        if (integer_ || scrub_) {
            drag_value_ = std::clamp(drag_value_, double(minimum_), double(maximum_));
        }
        if (property_ == Property::SCALE || property_ == Property::SIZE) {
            drag_value_ = std::max(drag_value_, property_ == Property::SCALE ? .001 : .01);
        }
        const auto previous = value_;
        Send(Phase::PREVIEW, static_cast<float>(drag_value_));
        if (scrub_ && previous != value_) {
            scrub_(value_, false);
        }
    }
    if (event.type_ == Type::UP) {
        const bool click = !dragging_;
        EndDrag(true);
        if (click) {
            BeginText();
        }
    }
    return true;
}

/**
 * @brief Escape takes priority over the workspace's Back action while dragging.
 * @param key Shortcut packet.
 * @return True if a scrub was cancelled.
 */
bool TransformField::OnKeyInput(const UI::KeyEvent& key) {
    if (pressed_ && key.pressed_ && (key.symbol_ == 27 || key.symbol_ == 0xff1b)) {
        EndDrag(false);
        return true;
    }
    return false;
}

/**
 * @brief Reopen the selected field with Enter after a commit.
 * @param event Native editing command.
 * @return True if the readout handled the command.
 */
bool TransformField::OnTextInput(const UI::TextInputEvent& event) {
    if (event.type_ != UI::TextInputEvent::Type::COMMAND) {
        return false;
    }
    if (event.command_ == UI::TextCommand::ESCAPE && pressed_) {
        EndDrag(false);
        return true;
    }
    if (event.command_ == UI::TextCommand::ENTER && !pressed_) {
        BeginText();
        return true;
    }
    return false;
}
}
