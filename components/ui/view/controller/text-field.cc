/**
 * @file text-field.cc
 * @brief Implements grapheme-aware editing and Skia paragraph painting.
 */

#include "text-field.h"

#include "../../attr/attributes.h"
#include "../../renderer/text/text-layout.h"
#include "../../renderer/paint-border-style.h"
#include "../../platform/unicode.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skunicode/include/SkUnicode_icu.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <utility>

namespace XOS::UI {
namespace Detail {

/**
 * @brief Resolved text geometry in logical coordinates shared by drawing and native input.
 */
struct TextFieldGeometry {
    /**
     * @brief View-local text clip.
     */
    SkRect viewport_ = SkRect::MakeEmpty();

    /**
     * @brief View-local insertion caret.
     */
    SkRect caret_ = SkRect::MakeEmpty();

    /**
     * @brief View-local origin of the shaped paragraph.
     */
    SkPoint origin_ = SkPoint::Make(0, 0);

    /**
     * @brief Scroll offset to commit when this geometry is painted.
     */
    SkPoint scroll_ = SkPoint::Make(0, 0);
};

}

namespace {

using namespace skia::textlayout;

/**
 * @brief Space between the editor outline and paragraph in logical pixels.
 */
constexpr float kInset = 8;

/**
 * @brief Vertical clip inset that leaves room for overshoots and descenders in single-line fields.
 */
constexpr float kSingleLineVerticalInset = 2;

/**
 * @brief Nominal caret and minimum line height as a multiple of the font size.
 */
constexpr float kCaretHeightScale = 1.25f;

/**
 * @brief Duration of each visible or hidden caret phase.
 */
constexpr std::chrono::milliseconds kCaretPhase{500};

/**
 * @brief Maximum number of stored undo or redo states.
 */
constexpr std::size_t kUndoLimit = 64;

/**
 * @brief Collect caret stops for a UTF-16 string using ICU grapheme segmentation.
 * @param text Borrowed committed text.
 * @return Ordered UTF-16 offsets, including both ends.
 */
std::vector<std::uint32_t> FindGraphemeBreaks(std::u16string_view text) {
    std::vector<std::uint32_t> breaks{0};
    if (!text.empty()) {
        if (auto unicode = Detail::GetTextUnicode()) {
            auto iterator = unicode->makeBreakIterator(SkUnicode::BreakType::kGraphemes);
            if (iterator && iterator->setText(text.data(), static_cast<int>(text.size()))) {
                for (auto pos = iterator->first(); !iterator->isDone(); pos = iterator->next()) {
                    if (pos > 0) {
                        breaks.push_back(static_cast<std::uint32_t>(pos));
                    }
                }
            }
        }
        if (breaks.back() != text.size()) {
            breaks.push_back(static_cast<std::uint32_t>(text.size()));
        }
    }
    return breaks;
}

/**
 * @brief Clamp a UTF-16 offset to the nearest preceding grapheme boundary.
 * @param breaks Valid ordered grapheme offsets.
 * @param index Requested position.
 * @return Position of a valid caret boundary.
 */
std::size_t ClampBoundary(const std::vector<std::uint32_t>& breaks, std::size_t index) {
    return *std::prev(std::upper_bound(breaks.begin(), breaks.end(), index));
}

}

/**
 * @brief Initialize the editor with a neutral fill and default viewport.
 */
TextField::TextField() {
    SetBackground(SK_ColorWHITE);
    static_cast<void>(SetCornerRadius(5));
}

/**
 * @brief Release the shaped paragraph and edit history.
 */
TextField::~TextField() = default;

/**
 * @brief Parse editor behavior and appearance attributes.
 * @param name Declarative property.
 * @param value UTF-8 property value.
 * @return True when applied successfully.
 */
bool TextField::SetAttribute(std::string_view name, std::string_view value) {
    if (const auto applied = Detail::SetTextAppearance(appearance_, name, value)) {
        if (*applied) {
            cap_height_.reset();
            InvalidateText();
            InvalidateMeasurement();
        }
        return *applied;
    }
    if (name == "text") {
        return SetText(value);
    }
    if (name == "placeholder") {
        placeholder_ = Detail::ToUtf16(value);
        InvalidateText();
        return true;
    }
    if (name == "placeholder-color") {
        const auto color = Detail::ParseColor(value);
        if (!color && value != "inherit") {
            return false;
        }
        if (placeholder_color_ != color) {
            placeholder_color_ = color;
            InvalidateText();
        }
        return true;
    }
    if (name == "input-type") {
        if (value == "text") {
            return SetInputType(InputType::TEXT);
        }
        if (value == "number") {
            return SetInputType(InputType::NUMBER);
        }
        if (value == "integer") {
            return SetInputType(InputType::INTEGER);
        }
        if (value == "password") {
            return SetInputType(InputType::PASSWORD);
        }
        return false;
    }
    if (name == "multiline") {
        const auto multiline = Detail::ParseBoolean(value);
        return multiline && SetMultiline(*multiline);
    }
    if (name == "max-length") {
        if (value.empty()) {
            return false;
        }
        std::size_t size   = 0;
        const auto* end    = value.data() + value.size();
        const auto  parsed = std::from_chars(value.data(), end, size);
        if (parsed.ec != std::errc{} || parsed.ptr != end || size > 1048576 ||
            edit_.text_.size() > size) {
            return false;
        }
        max_length_ = size;
        undo_.clear();
        redo_.clear();
        return true;
    }
    if (name == "font-size") {
        if (const auto size = Detail::ParseNumber(value); size && *size > 0 && *size <= 512) {
            font_size_ = *size;
            cap_height_.reset();
            InvalidateText();
            InvalidateMeasurement();
            return true;
        }
        return false;
    }
    if (name == "text-vertical-align") {
        if (value != "top" && value != "center" && value != "bottom") {
            return false;
        }
        vertical_alignment_ = value == "top" ? 0.f : value == "center" ? 0.5f : 1.f;
        Invalidate();
        return true;
    }
    if (name == "text-color" || name == "accent-color") {
        if (const auto color = Detail::ParseColor(value)) {
            (name == "text-color" ? text_color_ : accent_) = *color;
            InvalidateText();
            return true;
        }
        return false;
    }
    if (name == "outline-color") {
        if (const auto color = Detail::ParseColor(value)) {
            outline_color_ = *color;
            Invalidate();
            return true;
        }
        return false;
    }
    if (name == "outline-width") {
        if (const auto width = Detail::ParseNumber(value); width && *width >= 0) {
            outline_width_ = *width;
            Invalidate();
            return true;
        }
        return false;
    }
    return Element::SetAttribute(name, value);
}

/**
 * @brief Store committed text supplied by the application.
 * @param text UTF-8 value.
 * @return True when valid for the current input mode.
 */
bool TextField::SetText(std::string_view text) {
    auto value = Detail::ToUtf16(text);
    if ((!text.empty() && value.empty()) || !IsValid(value)) {
        return false;
    }
    edit_.text_  = std::move(value);
    edit_.caret_ = edit_.anchor_ = edit_.text_.size();
    std::vector<std::uint32_t>().swap(grapheme_breaks_);
    undo_.clear();
    redo_.clear();
    CancelTextComposition();
    InvalidateText();
    return true;
}

/**
 * @brief Read the field's committed value.
 * @return Owned UTF-8 string.
 */
std::string TextField::GetText() const {
    return Detail::ToUtf8(edit_.text_);
}

/**
 * @brief Change validation rules while preserving a compatible value.
 * @param type Requested text input mode.
 * @return True when the new mode was installed.
 */
bool TextField::SetInputType(InputType type) {
    const auto previous = input_type_;
    input_type_         = type;
    if (!IsValid(edit_.text_) || (multiline_ && type != InputType::TEXT)) {
        input_type_ = previous;
        return false;
    }
    undo_.clear();
    redo_.clear();
    CancelTextComposition();
    if (previous != input_type_ &&
        (previous == InputType::PASSWORD || input_type_ == InputType::PASSWORD)) {
        InvalidateAccessibilityTree();
    }
    InvalidateText();
    return true;
}

/**
 * @brief Set whether the field supports multiple lines.
 * @param multiline True for multiline input and wrapping.
 * @return True after applying a compatible mode.
 */
bool TextField::SetMultiline(bool multiline) {
    const auto previous = multiline_;
    multiline_          = multiline;
    if (!IsValid(edit_.text_) || (multiline && input_type_ != InputType::TEXT)) {
        multiline_ = previous;
        return false;
    }
    undo_.clear();
    redo_.clear();
    if (previous != multiline_) {
        InvalidateAccessibilityTree();
    }
    InvalidateText();
    InvalidateMeasurement();
    return true;
}

/**
 * @brief Apply a grapheme-aligned selection and reset the current preedit.
 * @param anchor Selection anchor in UTF-16 code units.
 * @param caret Moving endpoint in UTF-16 code units.
 */
void TextField::SetSelection(std::size_t anchor, std::size_t caret) {
    const auto& breaks = GetGraphemeBreaks();
    ++revision_;
    edit_.anchor_ = ClampBoundary(breaks, anchor);
    edit_.caret_  = ClampBoundary(breaks, caret);
    CancelTextComposition();
    reveal_caret_ = true;
    ResetCaretBlink();
}

/**
 * @brief Replace the direct edit change handler.
 * @param handler Owned callback or empty.
 */
void TextField::SetOnTextChanged(std::function<void(TextField&)> handler) {
    changed_ =
        handler ? std::make_shared<std::function<void(TextField&)>>(std::move(handler)) : nullptr;
}

/**
 * @brief Include the editor in focus traversal.
 * @return True.
 */
bool TextField::AcceptsFocus() const noexcept {
    return true;
}

/**
 * @brief Use an I-beam over the editable text region.
 * @return TEXT cursor.
 */
CursorKind TextField::GetDefaultCursorKind() const noexcept {
    return CursorKind::TEXT;
}

/**
 * @brief Keep visual state and temporary composition in sync with focus.
 * @param focused New focus state.
 */
void TextField::OnFocusChanged(bool focused) {
    focused_      = focused;
    caret_active_ = false;
    reveal_caret_ = focused;
    ++revision_;
    if (!focused_) {
        dragging_ = false;
        CancelTextComposition();
    }
    if (!inactive_caption_.empty()) {
        if (!focused_) {
            scroll_.set(0, 0);
        }
        InvalidateText();
    }
    ResetCaretBlink();
}

/**
 * @brief Change unfocused presentation without changing text, selection or undo history.
 * @param text UTF-8 display text.
 */
void TextField::SetInactiveCaption(std::string_view text) {
    auto caption = Detail::ToUtf16(text);
    if (inactive_caption_ != caption) {
        inactive_caption_ = std::move(caption);
        if (!focused_) {
            InvalidateText();
        }
    }
}

/**
 * @brief Query native composition without copying surrounding text or editor geometry.
 * @return True while marked text is present.
 */
bool TextField::HasMarkedText() const noexcept {
    return !marked_.empty();
}

/**
 * @brief Place or extend a selection using paragraph hit testing.
 * @param event Element-local pointer input.
 * @return True for clicks and drags in the editor.
 */
bool TextField::OnPointer(const PointerEvent& event) {
    if (event.type_ == PointerEvent::Type::SCROLL) {
        const auto available = std::max(0.f, GetBounds().height() - 2 * kInset);
        if (multiline_ && paragraph_ && paragraph_->getHeight() > available) {
            const auto next =
                std::clamp(scroll_.y() + event.scroll_y_, 0.f, paragraph_->getHeight() - available);
            if (next != scroll_.y()) {
                scroll_.fY    = next;
                reveal_caret_ = false;
                Invalidate();
                return true;
            }
        }
        return false;
    }
    if (event.type_ == PointerEvent::Type::CANCEL) {
        const bool dragged = std::exchange(dragging_, false);
        if (dragged) {
            ResetCaretBlink();
        }
        return dragged;
    }
    const bool start = event.type_ == PointerEvent::Type::DOWN;
    if (!start && !dragging_) {
        return false;
    }
    dragging_ = event.type_ != PointerEvent::Type::UP;
    CancelTextComposition();
    LayoutText(std::max(1.f, GetBounds().width() - 2 * kInset));
    const auto hit = HitIndex(event.x_, event.y_);
    SetSelection(start ? hit : edit_.anchor_, hit);
    return true;
}

/**
 * @brief Apply an input method transaction or normalized editing command.
 * @param event Portable input event.
 * @return True when the editor used the event.
 */
bool TextField::OnTextInput(const TextInputEvent& event) {
    const auto first = std::min(edit_.anchor_, edit_.caret_);
    const auto last  = std::max(edit_.anchor_, edit_.caret_);
    const auto range =
        event.replacement_.value_or(marked_.empty() ? std::pair(first, last) : marked_range_);
    switch (event.type_) {
    case TextInputEvent::Type::MARK: {
        if (event.text_.empty()) {
            CancelTextComposition();
            return true;
        }
        const auto markFirst = std::min(range.first, edit_.text_.size());
        const auto markLast  = std::clamp(range.second, markFirst, edit_.text_.size());
        if (event.text_.size() <= max_length_ && Detail::IsWellFormedUtf16(event.text_) &&
            Detail::IsUtf16Boundary(edit_.text_, markFirst) &&
            Detail::IsUtf16Boundary(edit_.text_, markLast)) {
            const auto markOffset = [&](std::size_t index) {
                index = std::min(index, event.text_.size());
                return Detail::IsUtf16Boundary(event.text_, index) ? index : index - 1;
            };
            marked_range_        = {markFirst, markLast};
            marked_              = event.text_;
            marked_anchor_       = markOffset(event.mark_start_);
            marked_caret_        = markOffset(event.mark_end_);
            marked_caret_hidden_ = event.hide_mark_caret_;
            InvalidateText();
        }
        return true;
    }
    case TextInputEvent::Type::UNMARK: CancelTextComposition(); return true;
    case TextInputEvent::Type::CONFIRM_MARKED:
        if (!marked_.empty()) {
            static_cast<void>(Replace(range.first, range.second, marked_));
        }
        return true;
    case TextInputEvent::Type::COMMIT:
    case TextInputEvent::Type::REPLACE:
        static_cast<void>(Replace(
            range.first,
            range.second,
            event.text_,
            event.selection_after_,
            event.exact_replacement_));
        return true;
    case TextInputEvent::Type::COMMAND: return Execute(event.command_, event.extend_);
    }
    return false;
}

/**
 * @brief Return editor state using UTF-16 indices and a local candidate anchor.
 * @return Portable context with password values omitted.
 */
TextInputState TextField::GetTextInputState() const {
    TextInputState state;
    state.revision_  = revision_;
    state.enabled_   = focused_;
    state.multiline_ = multiline_;
    state.numeric_   = input_type_ == InputType::NUMBER || input_type_ == InputType::INTEGER;
    state.password_  = input_type_ == InputType::PASSWORD;
    if (!state.password_) {
        state.text_         = edit_.text_;
        state.marked_       = marked_;
        state.marked_start_ = marked_anchor_;
        state.marked_end_   = marked_caret_;
        state.anchor_       = edit_.anchor_;
        state.caret_        = edit_.caret_;
        if (!marked_.empty()) {
            state.marked_replacement_ = marked_range_;
        }
    }
    if (focused_) {
        const auto bounds   = GetBounds();
        const auto geometry = ResolveTextGeometry(SkRect::MakeWH(bounds.width(), bounds.height()));
        state.x_            = geometry.caret_.left();
        state.y_            = geometry.caret_.top();
        state.height_       = geometry.caret_.height();
    }
    return state;
}

/**
 * @brief Return the natural size of an editor before applying Yoga constraints.
 * @return Logical editor dimensions.
 */
SkSize TextField::MeasureContent() const noexcept {
    return SkSize::Make(180, font_size_ * (multiline_ ? 4.5f : 1.4f) + 2 * kInset);
}

/**
 * @brief Compute the caret phase from monotonic time and wake only at the next boundary.
 * @param timestamp Monotonic frame time.
 * @return False because a deadline schedules the next repaint.
 */
bool TextField::OnFrame(Window::Clock::time_point timestamp) {
    const bool previouslyVisible = caret_visible_;
    const bool active            = focused_ && HasActiveKeyboardFocus();
    if (active && !caret_active_) {
        caret_epoch_ = timestamp;
    }
    caret_active_ = active;
    caret_visible_ =
        active && (HasMarkedText() ? !marked_caret_hidden_ : edit_.anchor_ == edit_.caret_);
    if (caret_visible_ && !dragging_ && !HasMarkedText()) {
        const auto elapsed = std::max(Window::Clock::duration::zero(), timestamp - caret_epoch_);
        const auto phase   = elapsed / kCaretPhase;
        caret_visible_     = phase % 2 == 0;
        InvalidateAt(caret_epoch_ + (phase + 1) * kCaretPhase);
    }
    if (caret_visible_ != previouslyVisible) {
        MarkPaintDirty(caret_rect_);
    }
    return false;
}

/**
 * @brief Resolve one editor border so the focus outline never doubles the theme border.
 * @return Inactive theme or default border, or the active accent border.
 */
Detail::PaintBorderStyle TextField::GetPaintBorder() const noexcept {
    auto border = Element::GetPaintBorder();
    if (focused_ && outline_width_ > 0) {
        border.width_ = std::max(border.width_, outline_width_);
        border.color_ = accent_;
    } else if (border.width_ <= 0 || SkColorGetA(border.color_) == 0) {
        border.width_ = outline_width_;
        border.color_ = outline_color_;
    }
    // Unusually wide borders can cover the editor's content viewport and must paint last.
    border.paint_with_background_ = border.width_ <= kInset;
    return border;
}

/**
 * @brief Draw the shaped text, selection and native preedit within the viewport.
 * @param canvas Borrowed local canvas.
 * @param bounds Element-local bounds.
 */
void TextField::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    SkPaint paint;
    paint.setAntiAlias(true);

    const auto geometry = ResolveTextGeometry(bounds);
    caret_rect_         = geometry.caret_;
    if (geometry.viewport_.isEmpty()) {
        return;
    }
    if (focused_) {
        scroll_       = geometry.scroll_;
        reveal_caret_ = false;
    }
    const auto          x = geometry.origin_.x();
    const auto          y = geometry.origin_.y();
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.clipRect(geometry.viewport_);
    if (focused_ && edit_.anchor_ != edit_.caret_ && marked_.empty()) {
        paint.setColor(SkColorSetA(accent_, 80));
        const auto start = GetDisplayOffset(std::min(edit_.anchor_, edit_.caret_));
        const auto end   = GetDisplayOffset(std::max(edit_.anchor_, edit_.caret_));
        for (const auto& box : paragraph_->getRectsForRange(
                 start, end, RectHeightStyle::kMax, RectWidthStyle::kTight)) {
            canvas.drawRect(box.rect.makeOffset(x, y), paint);
        }
    }
    paragraph_->paint(&canvas, x, y);

    if (!marked_.empty() && input_type_ != InputType::PASSWORD) {
        paint.setColor(accent_);
        paint.setStrokeWidth(1);
        for (const auto& box : paragraph_->getRectsForRange(
                 marked_range_.first,
                 marked_range_.first + marked_.size(),
                 RectHeightStyle::kTight,
                 RectWidthStyle::kTight)) {
            canvas.drawLine(
                box.rect.left() + x,
                box.rect.bottom() + y,
                box.rect.right() + x,
                box.rect.bottom() + y,
                paint);
        }
    }
    if (caret_visible_) {
        paint.setColor(text_color_);
        canvas.drawRect(caret_rect_, paint);
    }
}

/**
 * @brief Validate a complete text value against the current input mode.
 * @param text Proposed committed text.
 * @return True when it can be represented without filtering.
 */
bool TextField::IsValid(std::u16string_view text) const noexcept {
    if (!Detail::IsWellFormedUtf16(text)) {
        return false;
    }
    if (text.size() > max_length_ || text.find(u'\0') != std::u16string_view::npos ||
        (!multiline_ && text.find_first_of(u"\r\n\u2028\u2029") != std::u16string_view::npos)) {
        return false;
    }
    if (input_type_ != InputType::NUMBER && input_type_ != InputType::INTEGER) {
        return true;
    }
    bool dot = false;
    for (std::size_t index = 0; index < text.size(); ++index) {
        const auto unit = text[index];
        if (unit >= u'0' && unit <= u'9') {
            continue;
        }
        if (index == 0 && (unit == u'-' || unit == u'+')) {
            continue;
        }
        if (unit == u'.' && !dot && input_type_ == InputType::NUMBER) {
            dot = true;
            continue;
        }
        return false;
    }
    return true;
}

/**
 * @brief Segment committed text once between changes to its contents.
 * @return UTF-16 boundaries in document order, including the beginning and end.
 */
const std::vector<std::uint32_t>& TextField::GetGraphemeBreaks() const {
    if (grapheme_breaks_.empty()) {
        grapheme_breaks_ = FindGraphemeBreaks(edit_.text_);
    }
    return grapheme_breaks_;
}

/**
 * @brief Replace a selection or native IME range in one reversible edit.
 * @param first Initial code unit of the requested range.
 * @param last End code unit of the requested range.
 * @param text Replacement text.
 * @param selectionAfter Optional selection in the resulting document.
 * @param exact True for an input method's explicit scalar-aligned range.
 * @return True when the resulting text meets field constraints.
 */
bool TextField::Replace(
    std::size_t                                        first,
    std::size_t                                        last,
    std::u16string_view                                text,
    std::optional<std::pair<std::size_t, std::size_t>> selectionAfter,
    bool                                               exact) {
    if (exact) {
        if (first > last || !Detail::IsUtf16Boundary(edit_.text_, first) ||
            !Detail::IsUtf16Boundary(edit_.text_, last)) {
            return false;
        }
    } else {
        const auto& breaks = GetGraphemeBreaks();
        first              = ClampBoundary(breaks, first);
        last               = ClampBoundary(breaks, std::max(first, last));
    }
    const auto retained = edit_.text_.size() - (last - first);
    if (text.size() > max_length_ - retained) {
        CancelTextComposition();
        return false;
    }
    auto next = edit_.text_;
    next.replace(first, last - first, text);
    CancelTextComposition();
    if (!IsValid(next)) {
        return false;
    }
    const bool changed = next != edit_.text_;
    if (changed) {
        // Passwords remain only in the current edit buffer.
        if (input_type_ != InputType::PASSWORD) {
            if (undo_.size() >= kUndoLimit) {
                undo_.pop_front();
            }
            undo_.push_back(edit_);
            redo_.clear();
        }
        edit_.text_ = std::move(next);
        grapheme_breaks_.clear();
    }
    edit_.anchor_ = edit_.caret_ = first + text.size();
    if (selectionAfter) {
        const auto& breaks = GetGraphemeBreaks();
        edit_.anchor_      = ClampBoundary(breaks, selectionAfter->first);
        edit_.caret_       = ClampBoundary(breaks, selectionAfter->second);
    } else if (edit_.caret_ > 0 && edit_.caret_ < edit_.text_.size()) {
        // Insertion or deletion can join characters on both sides of the edit.
        const auto& breaks = GetGraphemeBreaks();
        edit_.anchor_      = edit_.caret_ =
            *std::lower_bound(breaks.begin(), breaks.end(), edit_.caret_);
    }
    InvalidateText();
    if (changed) {
        NotifyChanged();
    }
    return true;
}

/**
 * @brief Execute keyboard navigation, editing, undo or submission.
 * @param command Portable keyboard action.
 * @param extend True to keep the current selection anchor.
 * @return True when the editor handled the action.
 */
bool TextField::Execute(TextCommand command, bool extend) {
    const auto first = std::min(edit_.anchor_, edit_.caret_);
    const auto last  = std::max(edit_.anchor_, edit_.caret_);
    auto       caret = edit_.caret_;
    switch (command) {
    case TextCommand::SELECT_ALL: SetSelection(0, edit_.text_.size()); return true;
    case TextCommand::UNDO:
    case TextCommand::REDO:       {
        auto& from = command == TextCommand::UNDO ? undo_ : redo_;
        auto& to   = command == TextCommand::UNDO ? redo_ : undo_;
        if (!from.empty()) {
            to.push_back(std::move(edit_));
            edit_ = std::move(from.back());
            from.pop_back();
            grapheme_breaks_.clear();
            CancelTextComposition();
            InvalidateText();
            NotifyChanged();
        }
        return true;
    }
    case TextCommand::ENTER:
        if (multiline_) {
            return Replace(first, last, u"\n");
        }
        static_cast<void>(EmitEvent("submit"));
        return true;
    case TextCommand::ESCAPE:         CancelTextComposition(); return true;
    case TextCommand::COPY:
    case TextCommand::CUT:
    case TextCommand::PASTE:
    case TextCommand::TAB:
    case TextCommand::ACTIVATE:       return false;
    case TextCommand::LEFT:
    case TextCommand::RIGHT:
    case TextCommand::BACKSPACE:
    case TextCommand::DELETE_FORWARD: {
        const auto& breaks = GetGraphemeBreaks();
        const auto  prev   = std::lower_bound(breaks.begin(), breaks.end(), caret);
        const auto  next   = std::upper_bound(breaks.begin(), breaks.end(), caret);
        const auto  left   = prev == breaks.begin() ? 0 : *std::prev(prev);
        const auto  right  = next == breaks.end() ? edit_.text_.size() : *next;
        if (command == TextCommand::BACKSPACE || command == TextCommand::DELETE_FORWARD) {
            if (first != last) {
                return Replace(first, last, {});
            }
            return command == TextCommand::BACKSPACE ? Replace(left, caret, {})
                                                     : Replace(caret, right, {});
        }
        caret = command == TextCommand::LEFT ? (!extend && first != last ? first : left)
                                             : (!extend && first != last ? last : right);
        break;
    }
    case TextCommand::HOME: {
        const auto before = caret ? edit_.text_.rfind(u'\n', caret - 1) : std::u16string::npos;
        caret             = before == std::u16string::npos ? 0 : before + 1;
        break;
    }
    case TextCommand::END: {
        const auto after = edit_.text_.find(u'\n', caret);
        caret            = after == std::u16string::npos ? edit_.text_.size() : after;
        break;
    }
    case TextCommand::UP:
    case TextCommand::DOWN: {
        if (!multiline_) {
            return false;
        }
        LayoutText(std::max(1.f, GetBounds().width() - 2 * kInset));
        const auto  geometry = GetCaret(caret);
        const float distance = command == TextCommand::UP ? -geometry.height() : geometry.height();
        caret                = HitIndex(
            geometry.left() + kInset + alignment_x_ - scroll_.x(),
            geometry.centerY() + distance + GetTextOriginY(scroll_.y()));
        break;
    }
    }
    SetSelection(extend ? edit_.anchor_ : caret, caret);
    return true;
}

/**
 * @brief Clear the current paragraph so paint can rebuild it from edited text.
 */
void TextField::InvalidateText() noexcept {
    ++revision_;
    paragraph_.reset();
    reveal_caret_ = true;
    ResetCaretBlink();
}

/**
 * @brief Make the next frame start in the visible phase.
 */
void TextField::ResetCaretBlink() noexcept {
    caret_epoch_ = Window::Clock::now();
    Invalidate();
}

/**
 * @brief Drop preedit state and repaint the committed value.
 */
void TextField::CancelTextComposition() noexcept {
    if (!marked_.empty()) {
        marked_.clear();
        marked_anchor_       = 0;
        marked_caret_        = 0;
        marked_caret_hidden_ = false;
        InvalidateText();
    }
}

/**
 * @brief Emit the committed edit while preserving password privacy.
 */
void TextField::NotifyChanged() {
    const auto       callback = changed_;
    ViewEvent::Value payload;
    if (input_type_ != InputType::PASSWORD) {
        payload = GetText();
    }
    if (EmitEvent("text-changed", std::move(payload)) && callback) {
        (*callback)(*this);
    }
}

/**
 * @brief Shape the display string with native font fallback and ICU segmentation.
 * @param width Available logical width before line wrapping.
 */
void TextField::LayoutText(float width) const {
    const auto direction = GetWritingDirection();
    if (paragraph_ && width == text_width_ && paragraph_direction_ == direction) {
        return;
    }
    paragraph_.reset();
    paragraph_direction_ = direction;
    text_width_          = width;
    std::u16string display;
    if (input_type_ == InputType::PASSWORD) {
        display.assign(GetGraphemeBreaks().size() - 1, u'\u2022');
    } else if (marked_.empty() && !focused_ && !inactive_caption_.empty()) {
        display = inactive_caption_;
    } else {
        display = edit_.text_;
        if (!marked_.empty()) {
            display.replace(
                marked_range_.first, marked_range_.second - marked_range_.first, marked_);
        }
    }
    display_length_        = display.size();
    const bool placeholder = display.empty() && !placeholder_.empty();
    TextStyle  textStyle;
    textStyle.setFontSize(font_size_);
    textStyle.setColor(
        placeholder ? placeholder_color_.value_or(SkColorSetA(text_color_, 110)) : text_color_);
    Detail::ApplyTextAppearance(textStyle, appearance_.get());
    if (!multiline_ && !cap_height_) {
        cap_height_ = Detail::GetTextCapHeight(textStyle);
    }
    ParagraphStyle style;
    style.setTextStyle(textStyle);
    const bool rtl = direction == YGDirectionRTL;
    style.setTextDirection(rtl ? TextDirection::kRtl : TextDirection::kLtr);
    style.setTextAlign(rtl && multiline_ ? TextAlign::kRight : TextAlign::kLeft);
    auto builder = ParagraphBuilder::make(style, Detail::GetTextFonts(), Detail::GetTextUnicode());
    if (!builder) {
        return;
    }
    builder->addText(placeholder ? placeholder_ : display);
    paragraph_             = builder->Build();
    const auto layoutWidth = multiline_ ? width : std::max(width, 1048576.f);
    paragraph_->layout(layoutWidth);
    alignment_x_ = rtl && !multiline_ ? std::max(0.f, width - paragraph_->getLongestLine() - 1) : 0;
}

/**
 * @brief Compute the geometry of the next frame using the current editor state.
 * @param bounds Last resolved bounds in editor-local logical pixels.
 * @return Candidate placement and the scroll offset that paint will commit.
 */
Detail::TextFieldGeometry TextField::ResolveTextGeometry(const SkRect& bounds) const {
    const auto viewport = bounds.makeInset(kInset, GetTextInsetY());
    if (viewport.isEmpty()) {
        return {};
    }
    LayoutText(viewport.width());
    if (!paragraph_) {
        return {};
    }

    const auto index  = marked_.empty() || input_type_ == InputType::PASSWORD
                            ? GetDisplayOffset(edit_.caret_)
                            : marked_range_.first + marked_caret_;
    const auto caret  = GetCaret(index);
    auto       scroll = scroll_;
    if (focused_ && reveal_caret_) {
        // Preview the scroll so an immediate native query sees the same point as the next paint.
        if (caret.left() < scroll.x()) {
            scroll.fX = caret.left();
        } else if (caret.right() - scroll.x() > viewport.width()) {
            scroll.fX = caret.right() - viewport.width();
        }
        if (caret.top() < scroll.y()) {
            scroll.fY = caret.top();
        } else if (caret.bottom() - scroll.y() > viewport.height()) {
            scroll.fY = caret.bottom() - viewport.height();
        }
    }

    const auto origin =
        SkPoint::Make(kInset + alignment_x_ - scroll.x(), GetTextOriginY(scroll.y()));
    auto candidate = caret.makeOffset(origin.x(), origin.y());
    if (IsCenteredSingleLine()) {
        const auto height = std::min(font_size_ * kCaretHeightScale, viewport.height());
        candidate         = SkRect::MakeXYWH(
            candidate.left(), viewport.centerY() - height / 2, candidate.width(), height);
    }
    return {viewport, candidate, origin, scroll};
}

/**
 * @brief Translate a committed position to the corresponding shaped display position.
 * @param offset Committed UTF-16 offset.
 * @return UTF-16 position or password bullet index.
 */
std::size_t TextField::GetDisplayOffset(std::size_t offset) const noexcept {
    return input_type_ != InputType::PASSWORD || grapheme_breaks_.empty()
               ? offset
               : static_cast<std::size_t>(
                     std::lower_bound(grapheme_breaks_.begin(), grapheme_breaks_.end(), offset) -
                     grapheme_breaks_.begin());
}

/**
 * @brief Test for both ways of requesting visual single-line centering.
 * @return True when the widget should center the text and the painted caret.
 */
bool TextField::IsCenteredSingleLine() const noexcept {
    return !multiline_ && vertical_alignment_.value_or(.5f) == .5f;
}

/**
 * @brief Preserve the original inset for explicit edge alignment and multiline editing.
 * @return Logical top and bottom text inset.
 */
float TextField::GetTextInsetY() const noexcept {
    return IsCenteredSingleLine() ? kSingleLineVerticalInset : kInset;
}

/**
 * @brief Use one origin for painting, selection, hit testing and input-method coordinates.
 * @param scrollY Vertical scroll distance in logical pixels.
 * @return Vertical origin in editor-local logical pixels.
 */
float TextField::GetTextOriginY(float scrollY) const noexcept {
    const float inset     = GetTextInsetY();
    const float alignment = vertical_alignment_.value_or(multiline_ ? 0.f : .5f);
    if (alignment == 0 || !paragraph_) {
        return inset - scrollY;
    }
    const auto blockHeight = std::max(paragraph_->getHeight(), font_size_ * kCaretHeightScale);
    const auto height      = GetBounds().height();
    const auto spare       = height - 2 * inset - blockHeight;
    if (spare <= 0) {
        return inset - scrollY;
    }
    if (IsCenteredSingleLine() && cap_height_) {
        const auto baseline = paragraph_->getAlphabeticBaseline();
        if (std::isfinite(baseline) && baseline > 0) {
            // Align the typeface's cap band, which remains stable as the user edits the string.
            const auto centered = (height + *cap_height_) / 2 - baseline;
            return std::clamp(centered, inset, inset + spare);
        }
    }
    return inset + alignment * spare;
}

/**
 * @brief Map a display-text offset to a caret rectangle after shaping.
 * @param index UTF-16 code unit offset in the display string.
 * @return Logical paragraph-local caret rectangle.
 */
SkRect TextField::GetCaret(std::size_t index) const {
    const auto height = font_size_ * kCaretHeightScale;
    if (!paragraph_ || display_length_ == 0) {
        const auto x = paragraph_direction_ == YGDirectionRTL
                           ? std::max(0.f, text_width_ - alignment_x_ - 1)
                           : 0.f;
        return SkRect::MakeXYWH(x, 0, 1, height);
    }
    index            = std::min(index, display_length_);
    const bool after = index == display_length_;
    // A one-code-unit selection can cut a surrogate pair or a joined emoji cluster.
    Paragraph::GlyphInfo glyph;
    if (paragraph_->getGlyphInfoAtUTF16Offset(after ? index - 1 : index, &glyph)) {
        const auto& bounds = glyph.fGraphemeLayoutBounds;
        const bool  right  = after == (glyph.fDirection == TextDirection::kLtr);
        return SkRect::MakeXYWH(
            right ? bounds.right() : bounds.left(),
            bounds.top(),
            1,
            std::max(height, bounds.height()));
    }
    return SkRect::MakeXYWH(0, std::max(0.f, paragraph_->getHeight() - height), 1, height);
}

/**
 * @brief Resolve pointer location to a committed caret position.
 * @param x Element-local horizontal input.
 * @param y Element-local vertical input.
 * @return Closest committed UTF-16 grapheme boundary.
 */
std::size_t TextField::HitIndex(float x, float y) const {
    if (!paragraph_ || display_length_ == 0) {
        return 0;
    }
    const auto glyph = paragraph_->getGlyphPositionAtCoordinate(
        x - kInset - alignment_x_ + scroll_.x(), y - GetTextOriginY(scroll_.y()));
    const auto  index  = static_cast<std::size_t>(std::max(0, glyph.position));
    const auto& breaks = GetGraphemeBreaks();
    if (input_type_ == InputType::PASSWORD) {
        return breaks[std::min(index, breaks.size() - 1)];
    }
    return ClampBoundary(breaks, index);
}

/**
 * @brief Identify TextField to native accessibility clients.
 * @return The semantic role for this control.
 */
AccessibilityRole TextField::GetAccessibilityRole() const noexcept {
    return input_type_ == InputType::PASSWORD ? AccessibilityRole::PASSWORD_FIELD
                                              : multiline_ ? AccessibilityRole::TEXT_AREA
                                                           : AccessibilityRole::TEXT_FIELD;
}

/**
 * @brief Describe the control using its current displayed text or state.
 * @param node Snapshot receiving the exposed values.
 */
void TextField::DescribeAccessibility(AccessibilityNode& node) const {
    node.name_ = Detail::ToUtf8(placeholder_);
    if (input_type_ != InputType::PASSWORD) {
        node.value_ = GetText();
    }
}

}
