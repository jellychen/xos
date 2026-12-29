/**
 * @file text-field.cc
 * @brief Implements grapheme-aware editing and Skia paragraph painting.
 */

#include "text-field.h"

#include "scroll-bar.h"
#include "text-block-layout.h"
#include "text-word-navigation.h"
#if !defined(XOS_UI_DISABLE_VIEW_MENU_WINDOW)
#include "../../x/menu-window.h"
#endif
#include "../../attr/attributes.h"
#include "../../../renderer/text/text-layout.h"
#include "../../../renderer/paint-border-style.h"
#include "../../../backend/unicode.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkTypeface.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skunicode/include/SkUnicode_icu.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kTextAttribute[]                = "text";
constexpr char kCaretWidthAttribute[]          = "caret-width";
constexpr char kCaretStyleAttribute[]          = "caret-style";
constexpr char kPlaceholderAttribute[]         = "placeholder";
constexpr char kPlaceholderColorAttribute[]    = "placeholder-color";
constexpr char kCaretColorAttribute[]          = "caret-color";
constexpr char kSelectionColorAttribute[]      = "selection-color";
constexpr char kInputTypeAttribute[]           = "input-type";
constexpr char kMultilineAttribute[]           = "multiline";
constexpr char kSmoothScrollingAttribute[]     = "smooth-scrolling";
constexpr char kVerticalScrollbarAttribute[]   = "vertical-scrollbar";
constexpr char kScrollbarTrackColorAttribute[] = "scrollbar-track-color";
constexpr char kScrollbarThumbColorAttribute[] = "scrollbar-thumb-color";
constexpr char kMaxLengthAttribute[]           = "max-length";
constexpr char kFontSizeAttribute[]            = "font-size";
constexpr char kTextVerticalAlignAttribute[]   = "text-vertical-align";
constexpr char kTextColorAttribute[]           = "text-color";
constexpr char kAccentColorAttribute[]         = "accent-color";
constexpr char kOutlineColorAttribute[]        = "outline-color";
constexpr char kOutlineWidthAttribute[]        = "outline-width";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char     kBar[]            = "bar";
constexpr char     kBlock[]          = "block";
constexpr char     kInherit[]        = "inherit";
constexpr char     kNumber[]         = "number";
constexpr char     kInteger[]        = "integer";
constexpr char     kPassword[]       = "password";
constexpr char     kTop[]            = "top";
constexpr char     kCenter[]         = "center";
constexpr char     kBottom[]         = "bottom";
constexpr char     kCut[]            = "Cut";
constexpr char     kCopy[]           = "Copy";
constexpr char     kPaste[]          = "Paste";
constexpr char     kSelectAllText[]  = "Select All";
constexpr char     kClear[]          = "Clear";
constexpr char16_t kHardLineBreaks[] = u"\r\n\u2028\u2029";
constexpr char16_t kNewline[]        = u"\n";

/**
 * @brief Localization keys and layout element identifiers.
 */
constexpr char kEditCutKey[]       = "ui.edit.cut";
constexpr char kEditCopyKey[]      = "ui.edit.copy";
constexpr char kEditPasteKey[]     = "ui.edit.paste";
constexpr char kEditSelectAllKey[] = "ui.edit.select-all";
constexpr char kEditClearKey[]     = "ui.edit.clear";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kSubmitEvent[]      = "submit";
constexpr char kTextChangedEvent[] = "text-changed";

}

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
 * @brief Width of the interactive scrollbar track in logical pixels.
 */
constexpr float kScrollbarWidth = 12;

/**
 * @brief Gap between the text viewport and the scrollbar in logical pixels.
 */
constexpr float kScrollbarGap = 4;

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
 * @brief Maximum number of retained committed edits.
 */
constexpr std::size_t kUndoLimit = 64;

/**
 * @brief Default committed UTF-16 limit for an ordinary single-line editor.
 */
constexpr std::size_t kSingleLineLimit = 65536;

/**
 * @brief Default committed UTF-16 limit for a multiline editor.
 */
constexpr std::size_t kMultilineLimit = 1048576;

/**
 * @brief Maximum explicit UTF-16 capacity, including room for large document editors.
 */
constexpr std::size_t kExplicitTextLimit = 8 * kMultilineLimit;

/**
 * @brief Maximum distance to search for a reliable local grapheme boundary.
 */
constexpr std::size_t kGraphemeContext = 4096;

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
 * @brief Identify common characters whose Unicode grapheme break property is Other.
 * @param unit UTF-16 code unit next to a proposed boundary.
 * @return True for printable ASCII and basic unified ideographs.
 */
bool IsSimpleGrapheme(char16_t unit) noexcept {
    return (unit >= u' ' && unit <= u'~') || (unit >= u'\u4e00' && unit <= u'\u9fff');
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
    bool changed = false;
    if (const auto applied = Detail::SetTextAppearance(appearance_, name, value, &changed)) {
        if (changed) {
            cap_height_.reset();
            InvalidateText();
            InvalidateMeasurement();
        }
        return *applied;
    }
    if (name == kTextAttribute) {
        return SetText(value);
    }
    if (name == kCaretWidthAttribute) {
        const auto width = Detail::ParseNumber(value);
        return width && SetCaretWidth(*width);
    }
    if (name == kCaretStyleAttribute) {
        if (value != kBar && value != kBlock) {
            return false;
        }
        if (const bool block = value == kBlock; block_caret_ != block) {
            block_caret_ = block;
            InvalidateSelection();
        }
        return true;
    }
    if (name == kPlaceholderAttribute) {
        if (Detail::EqualsUtf8(placeholder_, value)) {
            return true;
        }
        auto placeholder = Detail::ToUtf16(value);
        if (placeholder.empty() && !value.empty()) {
            return false;
        }
        placeholder_ = std::move(placeholder);
        InvalidateText();
        return true;
    }
    if (name == kPlaceholderColorAttribute) {
        const auto color = Detail::ParseColor(value);
        if (!color && value != kInherit) {
            return false;
        }
        if (placeholder_color_ != color) {
            placeholder_color_ = color;
            InvalidateText();
        }
        return true;
    }
    if (name == kCaretColorAttribute || name == kSelectionColorAttribute) {
        const auto color = Detail::ParseColor(value);
        if (!color && value != kInherit) {
            return false;
        }
        auto& current = name == kCaretColorAttribute ? caret_color_ : selection_color_;
        if (current != color) {
            current = color;
            Invalidate();
        }
        return true;
    }
    if (name == kInputTypeAttribute) {
        if (value == kTextAttribute) {
            return SetInputType(InputType::TEXT);
        }
        if (value == kNumber) {
            return SetInputType(InputType::NUMBER);
        }
        if (value == kInteger) {
            return SetInputType(InputType::INTEGER);
        }
        if (value == kPassword) {
            return SetInputType(InputType::PASSWORD);
        }
        return false;
    }
    if (name == kMultilineAttribute) {
        const auto multiline = Detail::ParseBoolean(value);
        return multiline && SetMultiline(*multiline);
    }
    if (name == kSmoothScrollingAttribute) {
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        SetSmoothScrolling(*enabled);
        return true;
    }
    if (name == kVerticalScrollbarAttribute) {
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        if (vertical_scrollbar_ != *enabled) {
            vertical_scrollbar_ = *enabled;
            scrollbar_grab_.reset();
            Invalidate();
        }
        return true;
    }
    if (name == kScrollbarTrackColorAttribute || name == kScrollbarThumbColorAttribute) {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        auto& current =
            name == kScrollbarTrackColorAttribute ? scrollbar_track_color_ : scrollbar_thumb_color_;
        if (current == *color) {
            return true;
        }
        current = *color;
        Invalidate();
        return true;
    }
    if (name == kMaxLengthAttribute) {
        if (value.empty()) {
            return false;
        }
        std::size_t size   = 0;
        const auto* end    = value.data() + value.size();
        const auto  parsed = std::from_chars(value.data(), end, size);
        if (parsed.ec != std::errc{} || parsed.ptr != end || size > kExplicitTextLimit ||
            edit_.text_.size() > size) {
            return false;
        }
        if (has_explicit_limit_ && max_length_ == size) {
            return true;
        }
        max_length_         = size;
        has_explicit_limit_ = true;
        undo_.clear();
        redo_.clear();
        return true;
    }
    if (name == kFontSizeAttribute) {
        const auto size = Detail::ParseNumber(value);
        return size && SetFontSize(*size);
    }
    if (name == kTextVerticalAlignAttribute) {
        if (value != kTop && value != kCenter && value != kBottom) {
            return false;
        }
        const float alignment = value == kTop ? 0.f : value == kCenter ? 0.5f : 1.f;
        if (vertical_alignment_ == alignment) {
            return true;
        }
        vertical_alignment_ = alignment;
        Invalidate();
        return true;
    }
    if (name == kTextColorAttribute || name == kAccentColorAttribute) {
        if (const auto color = Detail::ParseColor(value)) {
            auto& current = name == kTextColorAttribute ? text_color_ : accent_;
            if (current == *color) {
                return true;
            }
            current = *color;
            InvalidateText();
            return true;
        }
        return false;
    }
    if (name == kOutlineColorAttribute) {
        if (const auto color = Detail::ParseColor(value)) {
            if (outline_color_ == *color) {
                return true;
            }
            outline_color_ = *color;
            Invalidate();
            return true;
        }
        return false;
    }
    if (name == kOutlineWidthAttribute) {
        if (const auto width = Detail::ParseNumber(value); width && *width >= 0) {
            if (outline_width_ == *width) {
                return true;
            }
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
    /*
     * Structured editor replacements still go through SetCommittedText to reset their formatting.
     */
    if (Detail::EqualsUtf8(edit_.text_, text)) {
        return true;
    }
    auto value = Detail::ToUtf16(text);
    return (text.empty() || !value.empty()) && SetCommittedText(std::move(value));
}

/**
 * @brief Take an owned UTF-16 document through the same reset path as UTF-8 input.
 * @param value New text to validate and install.
 * @return True when the document was installed.
 */
bool TextField::SetCommittedText(std::u16string value) {
    if (!IsValid(value)) {
        return false;
    }
    CancelTextComposition();
    document_revision_ += edit_.text_ != value;
    edit_.text_  = std::move(value);
    edit_.caret_ = edit_.anchor_ = edit_.text_.size();
    OnCommittedTextReset();
    std::vector<std::uint32_t>().swap(grapheme_breaks_);
    undo_.clear();
    redo_.clear();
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
    if (type == input_type_) {
        return true;
    }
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
    if (multiline == multiline_) {
        return true;
    }
    const auto previous = multiline_;
    multiline_          = multiline;
    if (!IsValid(edit_.text_) || (multiline && input_type_ != InputType::TEXT)) {
        multiline_ = previous;
        return false;
    }
    if (!has_explicit_limit_) {
        max_length_ = multiline ? kMultilineLimit : std::max(kSingleLineLimit, edit_.text_.size());
    }
    undo_.clear();
    redo_.clear();
    if (previous != multiline_) {
        scroll_motion_.Cancel();
        InvalidateAccessibilityTree();
    }
    InvalidateText();
    InvalidateMeasurement();
    return true;
}

/**
 * @brief Use a physical face for single-line text. Null restores theme resolution.
 * @param face Face for single line font.
 * @param centered Centered for single line font.
 */
void TextField::SetSingleLineFont(sk_sp<SkTypeface> face, bool centered) {
    if (single_line_face_ == face && center_line_ == centered) {
        return;
    }
    single_line_face_ = std::move(face);
    center_line_      = centered;
    cap_height_.reset();
    InvalidateText();
    InvalidateMeasurement();
}

/**
 * @brief Update default text metrics for the field and its inherited paragraph styles.
 * @param size Logical font size.
 * @return True when the size is within the editor's supported bounds.
 */
bool TextField::SetFontSize(float size) noexcept {
    if (!std::isfinite(size) || size <= 0 || size > 512) {
        return false;
    }
    if (font_size_ != size) {
        font_size_ = size;
        cap_height_.reset();
        InvalidateText();
        InvalidateMeasurement();
    }
    return true;
}

/**
 * @brief Update the logical insertion bar width and invalidate its painted position.
 * @param width Positive width in logical pixels.
 * @return True when the width can be used by Skia.
 */
bool TextField::SetCaretWidth(float width) noexcept {
    if (!std::isfinite(width) || width <= 0) {
        return false;
    }
    if (caret_width_ != width) {
        caret_width_ = width;
        InvalidateSelection();
    }
    return true;
}

/**
 * @brief Get the configured logical width of the insertion bar.
 * @return Width in logical pixels before device scaling.
 */
float TextField::GetCaretWidth() const noexcept {
    return caret_width_;
}

/**
 * @brief Apply a grapheme-aligned selection and reset the current preedit.
 * @param anchor Selection anchor in UTF-16 code units.
 * @param caret Moving endpoint in UTF-16 code units.
 */
void TextField::SetSelection(std::size_t anchor, std::size_t caret) {
    edit_.anchor_ = AlignOffset(anchor);
    edit_.caret_  = AlignOffset(caret);
    CancelTextComposition();
    InvalidateSelection();
    OnEditorSelectionChanged();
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
 * @brief Avoid advertising text insertion on the scrollbar rail.
 * @param position Pointer in editor-local logical pixels.
 * @param captured True when the editor owns an active pointer gesture.
 * @return Arrow for the scrollbar and an I-beam while selecting text.
 */
CursorKind TextField::GetDefaultCursorKindAt(SkPoint position, bool captured) const noexcept {
    if (captured) {
        return scrollbar_grab_ ? CursorKind::ARROW
               : dragging_     ? CursorKind::TEXT
                               : CursorKind::AUTO;
    }
    if (vertical_scrollbar_) {
        const auto viewport = GetLocalTextViewport();
        if (GetScrollbarTrack(viewport).contains(position.x(), position.y()) &&
            GetVerticalScrollLimit(viewport) > 0) {
            return CursorKind::ARROW;
        }
    }
    return CursorKind::TEXT;
}

/**
 * @brief Discard text viewport inertia and contact samples while leaving editing state intact.
 */
void TextField::OnScrollCancelled() noexcept {
    scroll_motion_.Cancel();
}

/**
 * @brief Keep visual state and temporary composition in sync with focus.
 * @param focused New focus state.
 */
void TextField::OnFocusChanged(bool focused) {
    scroll_motion_.Cancel();
    focused_      = focused;
    caret_active_ = false;
    reveal_caret_ = focused;
    ++revision_;
    if (!focused_) {
        surrounding_context_.reset();
        dragging_ = false;
        scrollbar_grab_.reset();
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
 * @brief Update the wheel and momentum preference while keeping the displayed position.
 * @param enabled True when smooth scrolling is enabled.
 */
void TextField::SetSmoothScrolling(bool enabled) noexcept {
    scroll_motion_.SetEnabled(enabled);
}

/**
 * @brief Route wheel movement, scrollbar gestures and selection using one text viewport.
 * @param event Element-local pointer input.
 * @return True when the editor consumed the gesture.
 */
bool TextField::OnPointer(const PointerEvent& event) {
    const auto viewport = GetLocalTextViewport();
    if (event.type_ == PointerEvent::Type::SCROLL) {
        if (!multiline_ || viewport.isEmpty()) {
            return false;
        }
        LayoutText(viewport.width());
        const auto limit  = GetVerticalScrollLimit(viewport);
        const auto target = scroll_motion_.Handle(
            event, scroll_.y(), limit, HasDisplayClock(), Window::Clock::now(), viewport.height());
        if (!target) {
            return false;
        }
        if (scroll_motion_.IsActive()) {
            reveal_caret_ = false;
            Invalidate();
        }
        if (*target != scroll_.y()) {
            static_cast<void>(ScrollVertically(*target, viewport));
        }
        return true;
    }
    if (event.type_ == PointerEvent::Type::DOWN || event.type_ == PointerEvent::Type::CANCEL) {
        scroll_motion_.Cancel();
    }
    if ((vertical_scrollbar_ || scrollbar_grab_) && HandleScrollbarPointer(event, viewport)) {
        return true;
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
    LayoutText(std::max(1.f, viewport.width()));
    const auto hit = HitIndex(event.x_, event.y_);
    SetSelection(start ? hit : edit_.anchor_, hit);
    return true;
}

/**
 * @brief Offer clipboard and clearing commands without changing the current selection.
 * @param position Pointer location inside the editor.
 * @return True when a context menu was opened.
 */
bool TextField::OnContextMenu(SkPoint position) {
#if !defined(XOS_UI_DISABLE_VIEW_MENU_WINDOW)
    if (!RequestFocus()) {
        return false;
    }
    const auto weak   = weak_from_this();
    const auto action = [weak](TextCommand command) {
        return [weak, command] {
            if (const auto element = weak.lock()) {
                auto& field = static_cast<TextField&>(*element);
                field.DispatchFocusedTextCommand(command);
            }
        };
    };
    const auto localized = [](std::string_view id, const char* fallback) {
        return LocalizationManager::GetInstance().Format(id).value_or(fallback);
    };
    const bool selection = edit_.anchor_ != edit_.caret_ && input_type_ != InputType::PASSWORD;
    const bool hasText   = !edit_.text_.empty();
    auto       style     = MenuStyle::FromAppearance(GetWindowAppearance());
    style.width_         = 184;
    return MenuWindow::Open(
        *this,
        {
            {.text_      = localized(kEditCutKey, kCut),
             .on_select_ = action(TextCommand::CUT),
             .enabled_   = selection},
            {.text_      = localized(kEditCopyKey, kCopy),
             .on_select_ = action(TextCommand::COPY),
             .enabled_   = selection},
            {.text_ = localized(kEditPasteKey, kPaste), .on_select_ = action(TextCommand::PASTE)},
            {},
            {.text_      = localized(kEditSelectAllKey, kSelectAllText),
             .on_select_ = action(TextCommand::SELECT_ALL),
             .enabled_   = hasText},
            {.text_ = localized(kEditClearKey, kClear),
             .on_select_ =
                 [weak] {
                     if (const auto element = weak.lock()) {
                         auto& field = static_cast<TextField&>(*element);
                         if (field.DispatchFocusedTextCommand(TextCommand::SELECT_ALL)) {
                             field.DispatchFocusedTextCommand(TextCommand::DELETE_FORWARD);
                         }
                     }
                 }, .enabled_ = hasText}
    },
        position,
        style);
#else
    return Element::OnContextMenu(position);
#endif
}

/**
 * @brief Limit scroll travel using the current measured and estimated text extent.
 * @param viewport Editor-local text clip.
 * @return Nonnegative vertical movement range.
 */
double TextField::GetVerticalScrollLimit(const SkRect& viewport) const noexcept {
    return std::max(0.0, double(GetTextHeight()) - viewport.height());
}

/**
 * @brief Resolve the current text clip from the editor's last assigned size.
 * @return Text clip in local coordinates, irrespective of parent placement.
 */
SkRect TextField::GetLocalTextViewport() const noexcept {
    const auto bounds = GetBounds();
    return GetTextViewport(SkRect::MakeWH(bounds.width(), bounds.height()));
}

/**
 * @brief Move within the available scroll range without changing the editor selection.
 * @param offset Requested position in logical pixels.
 * @param viewport Current text clip.
 * @return True when the scroll position changed.
 */
bool TextField::ScrollVertically(double offset, const SkRect& viewport) noexcept {
    if (!std::isfinite(offset)) {
        return false;
    }
    const auto next = static_cast<float>(std::clamp(offset, 0.0, GetVerticalScrollLimit(viewport)));
    if (next == scroll_.y()) {
        return false;
    }
    scroll_.fY    = next;
    reveal_caret_ = false;
    Invalidate();
    return true;
}

/**
 * @brief Route track clicks and captured thumb drags without changing the caret.
 * @param event Editor-local pointer event.
 * @param viewport Current text clip beside the scrollbar.
 * @return True when the scrollbar owns the gesture.
 */
bool TextField::HandleScrollbarPointer(const PointerEvent& event, const SkRect& viewport) {
    const bool start = event.type_ == PointerEvent::Type::DOWN;
    if (!start && !scrollbar_grab_) {
        return false;
    }
    if (event.type_ == PointerEvent::Type::CANCEL) {
        scrollbar_grab_.reset();
        return true;
    }
    const auto track = GetScrollbarTrack(viewport);
    if (start && !track.contains(event.x_, event.y_)) {
        return false;
    }
    if (track.isEmpty()) {
        scrollbar_grab_.reset();
        return true;
    }
    LayoutText(viewport.width());
    const auto thumb =
        Detail::GetScrollThumb(track, GetTextHeight(), viewport.height(), scroll_.y());
    if (thumb.isEmpty()) {
        scrollbar_grab_.reset();
        return !start;
    }
    if (start) {
        scrollbar_grab_ =
            thumb.contains(event.x_, event.y_) ? (event.y_ - thumb.top()) / thumb.height() : .5f;
    }
    if (const auto fraction = Detail::GetScrollFraction(track, thumb, event.y_, *scrollbar_grab_)) {
        reveal_caret_ = false;
        if (*fraction == 1.0 && use_block_layout_) {
            block_layout_->MeasureTail(viewport.height());
        }
        static_cast<void>(
            ScrollVertically(*fraction * (GetTextHeight() - viewport.height()), viewport));
    }
    if (event.type_ == PointerEvent::Type::UP) {
        scrollbar_grab_.reset();
    }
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
    const auto updateMarkedSelection = [&](std::u16string_view marked) {
        const auto align = [&](std::size_t index) {
            index = std::min(index, marked.size());
            return Detail::IsUtf16Boundary(marked, index) ? index : index - 1;
        };
        marked_anchor_       = align(event.mark_start_);
        marked_caret_        = align(event.mark_end_);
        marked_caret_hidden_ = event.hide_mark_caret_;
    };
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
            const auto markedRange    = std::pair(markFirst, markLast);
            const bool displayChanged = marked_range_ != markedRange || marked_ != event.text_;
            if (displayChanged) {
                auto       candidate     = event.text_;
                const auto erased        = markLast - markFirst;
                const auto displayLength = edit_.text_.size() - erased + candidate.size();

                /*
                 * A full-layout preedit is already materialized in the paragraph index.
                 */
                const bool local =
                    use_block_layout_ && focused_ &&
                    (marked_.empty() || block_layout_->HasPreedit()) &&
                    (UsesHardLineLayout() || displayLength >= Detail::kLargeEditorTextLength) &&
                    block_layout_->SetPreedit(markFirst, erased, candidate);
                marked_       = std::move(candidate);
                marked_range_ = markedRange;
                updateMarkedSelection(marked_);
                if (local) {
                    display_length_ = displayLength;
                    InvalidateSelection();
                } else {
                    InvalidateText();
                }
            } else {
                updateMarkedSelection(marked_);
                InvalidateSelection();
            }
        }
        return true;
    }
    case TextInputEvent::Type::MARK_SELECTION:
        if (!marked_.empty()) {
            updateMarkedSelection(marked_);
            InvalidateSelection();
        }
        return true;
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
    return QueryTextInputState(TextInputQuery::FULL);
}

/**
 * @brief Resolve only the parts of the editor snapshot requested by the native operation.
 * @param query Requested text and candidate geometry.
 * @return Portable context with password values omitted.
 */
TextInputState TextField::QueryTextInputState(TextInputQuery query) const {
    TextInputState state;
    state.revision_  = revision_;
    state.enabled_   = focused_;
    state.multiline_ = multiline_;
    state.numeric_   = input_type_ == InputType::NUMBER || input_type_ == InputType::INTEGER;
    state.password_  = input_type_ == InputType::PASSWORD;
    if (!state.password_) {
        state.document_revision_ = document_revision_;
        state.text_length_       = edit_.text_.size();
        state.marked_length_     = marked_.size();
        if (query == TextInputQuery::FULL || query == TextInputQuery::TEXT) {
            state.text_   = edit_.text_;
            state.marked_ = marked_;
        }
        state.marked_start_ = marked_anchor_;
        state.marked_end_   = marked_caret_;
        state.anchor_       = edit_.anchor_;
        state.caret_        = edit_.caret_;
        if (!marked_.empty()) {
            state.marked_replacement_ = marked_range_;
        }
        if (focused_ && (query == TextInputQuery::SURROUNDING ||
                         query == TextInputQuery::VISIBLE_SURROUNDING)) {
            if (!surrounding_context_) {
                surrounding_context_ = Detail::MakeUtf8SurroundingText(
                    edit_.text_, state, Detail::kNativeSurroundingLimit);
            }
            state.surrounding_ = surrounding_context_;
        }
    }
    if (focused_ && query != TextInputQuery::SUMMARY && query != TextInputQuery::TEXT) {
        const auto bounds = GetBounds();
        const bool exactCaret =
            query != TextInputQuery::VISIBLE_CARET && query != TextInputQuery::VISIBLE_SURROUNDING;
        const auto geometry =
            ResolveTextGeometry(SkRect::MakeWH(bounds.width(), bounds.height()), exactCaret);
        if (exactCaret || SkRect::Intersects(geometry.caret_, geometry.viewport_)) {
            state.x_      = geometry.caret_.left();
            state.y_      = geometry.caret_.top();
            state.height_ = geometry.caret_.height();
        }
    }
    return state;
}

/**
 * @brief Return the natural size of an editor before applying Yoga constraints.
 * @return Logical editor dimensions.
 */
SkSize TextField::MeasureContent() const noexcept {
    return SkSize::Make(
        180, multiline_ ? font_size_ * 4.5f + 2 * kInset : std::max(24.f, font_size_ * 1.4f + 8));
}

/**
 * @brief Apply wheel motion on display frames and schedule a separate caret blink deadline.
 * @param timestamp Monotonic frame time.
 * @return True while wheel motion needs another native frame.
 */
bool TextField::OnFrame(Window::Clock::time_point timestamp) {
    if (scroll_motion_.IsActive()) {
        const auto viewport = GetLocalTextViewport();
        if (viewport.isEmpty() || !IsEnabled()) {
            scroll_motion_.Cancel();
        } else {
            LayoutText(viewport.width());
            if (const auto offset =
                    scroll_motion_.Advance(timestamp, GetVerticalScrollLimit(viewport))) {
                static_cast<void>(ScrollVertically(*offset, viewport));
            }
        }
    }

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
    return scroll_motion_.IsActive();
}

/**
 * @brief Resolve one editor border so the focus outline never doubles the theme border.
 * @return Inactive theme or default border, or the active accent border.
 */
Detail::PaintBorderStyle TextField::GetPaintBorder() const noexcept {
    auto border = Element::GetPaintBorder();
    if (focused_ && outline_width_ > 0 && HasActiveWindow()) {
        border.width_ = std::max(border.width_, outline_width_);
        border.color_ = accent_;
    } else if (border.width_ <= 0 || SkColorGetA(border.color_) == 0) {
        border.width_ = outline_width_;
        border.color_ = outline_color_;
    }

    /*
     * Unusually wide borders can cover the editor's content viewport and must paint last.
     */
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

    const auto geometry = ResolveTextGeometry(bounds, false);
    caret_rect_         = geometry.caret_;
    if (geometry.viewport_.isEmpty()) {
        return;
    }

    /*
     * A measured block can shift the visible anchor relative to its estimated position.
     */
    scroll_motion_.Translate(geometry.scroll_.y() - scroll_.y());
    scroll_ = geometry.scroll_;
    if (focused_) {
        reveal_caret_ = false;
    }
    const auto          x = geometry.origin_.x();
    const auto          y = geometry.origin_.y();
    SkAutoCanvasRestore restore(&canvas, true);
    if (GetTextGutterWidth() > 0) {
        PaintTextGutter(canvas, geometry.viewport_, y);
    }
    if (const auto track = GetScrollbarTrack(geometry.viewport_); !track.isEmpty()) {
        const auto thumb = Detail::GetScrollThumb(
            track, GetTextHeight(), geometry.viewport_.height(), scroll_.y());
        Detail::PaintScrollThumb(
            canvas, track, thumb, scrollbar_track_color_, scrollbar_thumb_color_);
    }
    canvas.clipRect(geometry.viewport_);
    if (caret_visible_ && block_caret_) {
        /*
         * Paint behind the shaped text so an insertion point over a character leaves it legible.
         */
        paint.setColor(caret_color_.value_or(SkColorSetA(accent_, 140)));
        canvas.drawRect(caret_rect_, paint);
    }
    const auto start      = GetDisplayOffset(std::min(edit_.anchor_, edit_.caret_));
    const auto end        = GetDisplayOffset(std::max(edit_.anchor_, edit_.caret_));
    const auto paintBlock = [&](Detail::TextBlockLayout::Block block) {
        const auto left      = x + block.left_;
        auto&      paragraph = *block.paragraph_->Get();
        const auto top       = y + block.top_;
        PaintEditorAttachments(
            canvas, paragraph, block.first_, block.last_, SkPoint::Make(left, top));
        if (focused_ && start < end && marked_.empty() && start < block.last_ &&
            end > block.first_) {
            const auto [first, last] = Detail::GetVisibleSelectionRange(
                paragraph,
                std::max(start, block.first_) - block.first_,
                std::min(end, block.last_) - block.first_,
                geometry.viewport_.top() - top,
                geometry.viewport_.bottom() - top);
            paint.setColor(selection_color_.value_or(SkColorSetA(accent_, 80)));
            for (const auto& box : paragraph.getRectsForRange(
                     first, last, RectHeightStyle::kMax, RectWidthStyle::kTight)) {
                canvas.drawRect(box.rect.makeOffset(left, top), paint);
            }
        }
        block.paragraph_->Paint(canvas, left, top);

        const auto markEnd = marked_range_.first + marked_.size();
        if (!marked_.empty() && input_type_ != InputType::PASSWORD &&
            marked_range_.first < block.last_ && markEnd > block.first_) {
            paint.setColor(accent_);
            paint.setStrokeWidth(1);
            for (const auto& box : paragraph.getRectsForRange(
                     std::max(marked_range_.first, block.first_) - block.first_,
                     std::min(markEnd, block.last_) - block.first_,
                     RectHeightStyle::kTight,
                     RectWidthStyle::kTight)) {
                canvas.drawLine(
                    box.rect.left() + x,
                    box.rect.bottom() + top,
                    box.rect.right() + x,
                    box.rect.bottom() + top,
                    paint);
            }
        }
    };
    if (use_block_layout_) {
        block_layout_->Visit(geometry.viewport_.top() - y, geometry.viewport_.height(), paintBlock);
    } else {
        paintBlock({&paragraph_, 0, display_length_, 0});
    }
    if (caret_visible_ && !block_caret_) {
        paint.setColor(caret_color_.value_or(text_color_));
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
        (!multiline_ && text.find_first_of(kHardLineBreaks) != std::u16string_view::npos)) {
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
 * @brief Align a caret to an ICU grapheme boundary using the minimum safe context.
 * @param offset Requested UTF-16 position.
 * @param forward True to choose the following boundary when inside a grapheme.
 * @return Safe committed position.
 */
std::size_t TextField::AlignOffset(std::size_t offset, bool forward) const {
    offset = std::min(offset, edit_.text_.size());
    if (offset == 0 || offset == edit_.text_.size() ||
        (IsSimpleGrapheme(edit_.text_[offset - 1]) && IsSimpleGrapheme(edit_.text_[offset]))) {
        return offset;
    }
    const auto align = [&](const auto& breaks, std::size_t position) {
        return forward ? *std::lower_bound(breaks.begin(), breaks.end(), position)
                       : ClampBoundary(breaks, position);
    };
    if (grapheme_breaks_.empty() && multiline_ &&
        edit_.text_.size() >= Detail::kLargeEditorTextLength) {
        const std::u16string_view text  = edit_.text_;
        const auto                limit = offset - std::min(offset, kGraphemeContext);
        auto                      begin = offset;
        while (begin > limit) {
            /*
             * A boundary between ordinary characters or before a hard break resets ICU context.
             */
            if ((IsSimpleGrapheme(text[begin - 1]) && IsSimpleGrapheme(text[begin])) ||
                (Detail::kTextHardBreaks.find(text[begin]) != std::u16string_view::npos &&
                 !(text[begin] == u'\n' && text[begin - 1] == u'\r'))) {
                break;
            }
            --begin;
        }
        if (begin == 0 || begin > limit) {
            auto end = std::min(text.size(), offset + kGraphemeContext);
            end -= !Detail::IsUtf16Boundary(text, end);
            const auto breaks = FindGraphemeBreaks(text.substr(begin, end - begin));
            const auto match  = begin + align(breaks, offset - begin);

            /*
             * A truncated cluster can create an artificial break at the end of the slice.
             */
            if (match < end || end == text.size()) {
                return match;
            }
        }
    }
    return align(GetGraphemeBreaks(), offset);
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
        first = AlignOffset(first);
        last  = AlignOffset(std::max(first, last));
    }
    const auto retained = edit_.text_.size() - (last - first);
    if (text.size() > max_length_ - retained) {
        CancelTextComposition();
        return false;
    }

    /*
     * Numeric grammar spans the whole value. Ordinary text only needs to validate the insertion.
     */
    auto           proposed = text;
    std::u16string numeric;
    if (input_type_ == InputType::NUMBER || input_type_ == InputType::INTEGER) {
        numeric = edit_.text_;
        numeric.replace(first, last - first, text);
        proposed = numeric;
    }
    if (!IsValid(proposed)) {
        CancelTextComposition();
        return false;
    }

    auto previous = std::u16string_view(edit_.text_).substr(first, last - first);
    auto prefix =
        static_cast<std::size_t>(std::ranges::mismatch(previous, text).in1 - previous.begin());
    prefix -= !Detail::IsUtf16Boundary(previous, prefix) || !Detail::IsUtf16Boundary(text, prefix);
    previous.remove_prefix(prefix);
    auto       insertion      = text.substr(prefix);
    const bool changed        = !previous.empty() || !insertion.empty();
    bool       retainedLayout = false;
    if (changed) {
        /*
         * Native replacements can include unchanged surrounding text on both sides.
         */
        auto suffix = static_cast<std::size_t>(
            std::mismatch(previous.rbegin(), previous.rend(), insertion.rbegin(), insertion.rend())
                .first -
            previous.rbegin());
        suffix -= !Detail::IsUtf16Boundary(previous, previous.size() - suffix) ||
                  !Detail::IsUtf16Boundary(insertion, insertion.size() - suffix);
        previous.remove_suffix(suffix);
        insertion.remove_suffix(suffix);
        auto* history  = input_type_ == InputType::PASSWORD ? nullptr : &undo_;
        retainedLayout = ReplaceCommittedSpan(first + prefix, previous.size(), insertion, history);
        if (history) {
            if (undo_.size() > kUndoLimit) {
                undo_.pop_front();
            }
            redo_.clear();
        }
    }

    const auto caret = first + text.size();
    if (selectionAfter) {
        edit_.anchor_ = AlignOffset(selectionAfter->first);
        edit_.caret_  = AlignOffset(selectionAfter->second);
    } else {
        /*
         * Insertion or deletion can join characters on both sides of the edit.
         */
        edit_.anchor_ = edit_.caret_ = AlignOffset(caret, true);
    }
    if (changed) {
        /*
         * Confirmation can borrow the marked string, so clear it after copying the replacement.
         */
        RefreshCommittedLayout(retainedLayout);
        NotifyChanged();
    } else {
        CancelTextComposition();
        InvalidateSelection();
    }
    OnEditorSelectionChanged();
    return true;
}

/**
 * @brief Apply one text and presentation transaction through the native editor history.
 * @param first Start of the UTF-16 interval.
 * @param count Number of original units to replace.
 * @param text Replacement document fragment.
 * @param install Synchronous presentation update.
 * @param selectionAfter Optional post-edit selection.
 * @return True when the transaction was valid and applied.
 */
bool TextField::ApplyDocumentEdit(
    std::size_t                                        first,
    std::size_t                                        count,
    std::u16string_view                                text,
    const std::function<void()>&                       install,
    std::optional<std::pair<std::size_t, std::size_t>> selectionAfter) {
    const std::u16string_view previous = edit_.text_;
    if (input_type_ != InputType::TEXT || first > previous.size() ||
        count > previous.size() - first || !Detail::IsUtf16Boundary(previous, first) ||
        !Detail::IsUtf16Boundary(previous, first + count) ||
        text.size() > max_length_ - (previous.size() - count) || !IsValid(text)) {
        return false;
    }
    if (count == 0 && text.empty()) {
        return true;
    }
    CancelTextComposition();
    const bool textChanged    = previous.substr(first, count) != text;
    bool       retainedLayout = false;
    if (textChanged) {
        retainedLayout = ReplaceCommittedSpan(first, count, text, &undo_, install);
        if (undo_.size() > kUndoLimit) {
            undo_.pop_front();
        }
        redo_.clear();
    } else {
        RecordPresentationEdit(first, count);
        if (install) {
            install();
        }
        InvalidateTextPresentation(first);
        retainedLayout = use_block_layout_;
    }
    const auto end             = first + text.size();
    const auto [anchor, caret] = selectionAfter.value_or(std::pair(end, end));
    edit_.anchor_              = AlignOffset(anchor);
    edit_.caret_               = AlignOffset(caret, true);
    RefreshCommittedLayout(retainedLayout);
    if (textChanged) {
        NotifyChanged();
    }
    OnEditorSelectionChanged();
    return true;
}

/**
 * @brief Replace only the changed span and keep the document and history in sync on failure.
 * @param offset Start of the replacement in UTF-16 code units.
 * @param eraseCount Number of code units to replace.
 * @param text Code units inserted at the offset.
 * @param history Stack receiving the operation that restores the displaced text and selection.
 * @param restorePresentation Restore presentation.
 * @return True when the block index was updated for the committed edit.
 */
bool TextField::ReplaceCommittedSpan(
    std::size_t                  offset,
    std::size_t                  eraseCount,
    std::u16string_view          text,
    std::deque<EditDelta>*       history,
    const std::function<void()>& restorePresentation) {
    if (history) {
        history->push_back({
            .text_                 = edit_.text_.substr(offset, eraseCount),
            .restore_presentation_ = CaptureEditPresentation(offset, eraseCount),
            .offset_               = offset,
            .erase_count_          = text.size(),
            .anchor_               = edit_.anchor_,
            .caret_                = edit_.caret_,
        });
    }
    try {
        edit_.text_.replace(offset, eraseCount, text);
    } catch (...) {
        if (history) {
            history->pop_back();
        }
        throw;
    }
    ++document_revision_;
    grapheme_breaks_.clear();
    OnCommittedTextSpliced(offset, eraseCount, text.size(), document_revision_);
    if (restorePresentation) {
        restorePresentation();
    }
    pending_splice_ = std::array{offset, eraseCount, text.size()};
    return use_block_layout_ && block_layout_->UsesHardLines() == UsesHardLineLayout() &&
           (UsesHardLineLayout() || edit_.text_.size() >= Detail::kLargeEditorTextLength) &&
           (marked_.empty() || block_layout_->HasPreedit()) &&
           (focused_ || inactive_caption_.empty()) &&
           block_layout_->UpdateSpan(offset, eraseCount, text);
}

/**
 * @brief Publish a ready block layout or discard the layout built from the previous display text.
 * @param retained True when the indexed blocks reflect the new committed text.
 */
void TextField::RefreshCommittedLayout(bool retained) noexcept {
    static_cast<void>(ClearMarkedText());
    if (retained) {
        display_length_ = edit_.text_.size();
        InvalidateSelection();
    } else {
        InvalidateText();
    }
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
            const auto& delta          = from.back();
            bool        retainedLayout = false;
            if (delta.presentation_only_) {
                to.push_back(
                    {.restore_presentation_ =
                         CaptureEditPresentation(delta.offset_, delta.erase_count_),
                     .offset_            = delta.offset_,
                     .erase_count_       = delta.erase_count_,
                     .anchor_            = edit_.anchor_,
                     .caret_             = edit_.caret_,
                     .presentation_only_ = true});
                delta.restore_presentation_();
                pending_splice_ = std::array{delta.offset_, delta.erase_count_, delta.erase_count_};
                InvalidateTextPresentation(delta.offset_);
                retainedLayout = use_block_layout_;
            } else {
                retainedLayout = ReplaceCommittedSpan(
                    delta.offset_,
                    delta.erase_count_,
                    delta.text_,
                    &to,
                    delta.restore_presentation_);
            }
            edit_.anchor_ = delta.anchor_;
            edit_.caret_  = delta.caret_;
            from.pop_back();
            RefreshCommittedLayout(retainedLayout);
            NotifyChanged();
            OnEditorSelectionChanged();
        }
        return true;
    }
    case TextCommand::ENTER:
        if (multiline_) {
            return Replace(first, last, kNewline);
        }
        static_cast<void>(EmitEvent(kSubmitEvent));
        return true;
    case TextCommand::ESCAPE:               CancelTextComposition(); return true;
    case TextCommand::COPY:
    case TextCommand::CUT:
    case TextCommand::PASTE:
    case TextCommand::TAB:
    case TextCommand::ACTIVATE:             return false;
    case TextCommand::LEFT:
    case TextCommand::RIGHT:
    case TextCommand::BACKSPACE:
    case TextCommand::DELETE_FORWARD:
    case TextCommand::PREVIOUS_WORD_START:
    case TextCommand::NEXT_WORD_START:
    case TextCommand::NEXT_WORD_END:
    case TextCommand::DELETE_WORD_BACKWARD:
    case TextCommand::DELETE_WORD_FORWARD:  {
        const bool wordDeletion = command == TextCommand::DELETE_WORD_BACKWARD ||
                                  command == TextCommand::DELETE_WORD_FORWARD;
        const bool deleting = command == TextCommand::BACKSPACE ||
                              command == TextCommand::DELETE_FORWARD || wordDeletion;
        const bool backward = command == TextCommand::LEFT || command == TextCommand::BACKSPACE ||
                              command == TextCommand::PREVIOUS_WORD_START ||
                              command == TextCommand::DELETE_WORD_BACKWARD;
        const bool word = wordDeletion || command == TextCommand::PREVIOUS_WORD_START ||
                          command == TextCommand::NEXT_WORD_START ||
                          command == TextCommand::NEXT_WORD_END;
        if (deleting && first != last) {
            return Replace(first, last, {});
        }
        if (!deleting && !extend && first != last) {
            caret = backward ? first : last;
            break;
        }
        auto adjacent = caret;
        if (!word) {
            adjacent = AlignOffset(
                backward ? caret - (caret > 0) : caret + (caret < edit_.text_.size()), !backward);
        } else if (input_type_ == InputType::PASSWORD) {
            /*
             * Treat a masked value as one word so motion cannot expose its word boundaries.
             */
            adjacent = backward ? 0 : edit_.text_.size();
        } else {
            using Motion = Detail::TextWordNavigation::Motion;
            if (!word_navigation_) {
                word_navigation_ = std::make_unique<Detail::TextWordNavigation>();
            }
            const auto motion = backward                                  ? Motion::PREVIOUS_START
                                : command == TextCommand::NEXT_WORD_START ? Motion::NEXT_START
                                                                          : Motion::NEXT_END;
            adjacent          = AlignOffset(
                word_navigation_->Move(edit_.text_, document_revision_, caret, motion), !backward);
        }
        if (deleting) {
            return backward ? Replace(adjacent, caret, {}) : Replace(caret, adjacent, {});
        }
        caret = adjacent;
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
        LayoutText(std::max(1.f, GetTextViewport(GetBounds()).width()));
        const auto  geometry = GetCaret(caret);
        const float distance = command == TextCommand::UP ? -geometry.height() : geometry.height();
        caret                = HitIndex(
            geometry.left() + kInset + GetTextGutterWidth() + alignment_x_ - scroll_.x(),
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
    paragraph_.Reset();
    use_block_layout_ = false;
    InvalidateSelection();
}

/**
 * @brief Drop styled paragraph caches when a specialized editor changes its formatter.
 */
void TextField::InvalidateTextPresentation() noexcept {
    block_layout_.reset();
    InvalidateText();
}

/**
 * @brief Retain the block height index and refresh only formatting-sensitive shapes.
 * @param first First changed unit in the committed text.
 */
void TextField::InvalidateTextPresentation(std::size_t first) noexcept {
    if (use_block_layout_ && block_layout_->UsesHardLines() == UsesHardLineLayout()) {
        block_layout_->InvalidatePresentation(first);
        InvalidateSelection();
    } else {
        InvalidateText();
    }
}

/**
 * @brief Borrow the committed editor text for a document-local operation.
 * @return UTF-16 view valid until the next committed edit.
 */
std::u16string_view TextField::GetCommittedTextView() const noexcept {
    return edit_.text_;
}

/**
 * @brief Leave document indexes to specialized editors.
 * @param offset Start of the committed replacement.
 * @param erased Number of code units removed.
 * @param inserted Number of code units inserted.
 * @param revision Revision after replacing the text.
 */
void TextField::OnCommittedTextSpliced(
    std::size_t   offset,
    std::size_t   erased,
    std::size_t   inserted,
    std::uint64_t revision) noexcept {
    static_cast<void>(offset);
    static_cast<void>(erased);
    static_cast<void>(inserted);
    static_cast<void>(revision);
}

/**
 * @brief Return the extra left-hand space used by a specialized editor.
 * @return Zero for an ordinary text field.
 */
float TextField::GetTextGutterWidth() const noexcept {
    return 0;
}

/**
 * @brief Leave the ordinary field's reserved space unadorned.
 * @param canvas Borrowed destination canvas.
 * @param viewport Current text viewport.
 * @param originY Current document origin in local coordinates.
 */
void TextField::PaintTextGutter(SkCanvas& canvas, const SkRect& viewport, float originY) {
    static_cast<void>(canvas);
    static_cast<void>(viewport);
    static_cast<void>(originY);
}

/**
 * @brief Locate visible baselines without scanning the whole paragraph.
 * @param viewport Current text viewport in local coordinates.
 * @param originY Current document origin in local coordinates.
 * @param visit Callback receiving a committed UTF-16 offset and local baseline.
 */
void TextField::VisitVisibleTextLines(
    const SkRect&                                  viewport,
    float                                          originY,
    const std::function<void(std::size_t, float)>& visit) {
    const auto lines = [&](Detail::TextBlockLayout::Block block) {
        auto*      paragraph = block.paragraph_->Get();
        const auto top       = originY + block.top_;
        const auto count     = static_cast<int>(paragraph->lineNumber());
        int        first     = 0;
        int        last      = count;
        while (first < last) {
            const int                     middle = first + (last - first) / 2;
            skia::textlayout::LineMetrics metric;
            if (!paragraph->getLineMetricsAt(middle, &metric)) {
                return;
            }
            if (top + metric.fBaseline + metric.fDescent < viewport.top()) {
                first = middle + 1;
            } else {
                last = middle;
            }
        }
        for (auto line = first; line < count; ++line) {
            skia::textlayout::LineMetrics metric;
            if (!paragraph->getLineMetricsAt(line, &metric) ||
                top + metric.fBaseline - metric.fAscent >= viewport.bottom()) {
                break;
            }
            auto position = block.first_ + metric.fStartIndex;
            if (!marked_.empty() && position >= marked_range_.first) {
                const auto displayEnd = marked_range_.first + marked_.size();
                position = position >= displayEnd ? position - displayEnd + marked_range_.second
                                                  : marked_range_.first;
            }
            visit(position, top + static_cast<float>(metric.fBaseline));
        }
    };
    if (use_block_layout_) {
        block_layout_->Visit(viewport.top() - originY, viewport.height(), lines);
    } else if (paragraph_.Get()) {
        lines({&paragraph_, 0, display_length_, 0});
    }
}

/**
 * @brief Append unstyled display text for an ordinary text field.
 * @param builder Borrowed Skia paragraph builder.
 * @param text Display text in UTF-16.
 * @param style Base style, already installed on the builder.
 * @param context Borrowed lexical state, unused by plain text.
 */
void TextField::AppendParagraphText(
    ParagraphBuilder&     builder,
    const std::u16string& text,
    const TextStyle&      style,
    std::u16string_view   context) const {
    static_cast<void>(style);
    static_cast<void>(context);
    builder.addText(text);
}

/**
 * @brief Use the existing text formatter when no display-offset-aware override is needed.
 * @param builder Borrowed paragraph builder.
 * @param text Displayed block contents.
 * @param style Default text style.
 * @param context Derived formatter state.
 * @param first UTF-16 display start.
 */
void TextField::AppendEditorText(
    ParagraphBuilder&     builder,
    const std::u16string& text,
    const TextStyle&      style,
    std::u16string_view   context,
    std::size_t           first) const {
    static_cast<void>(first);
    AppendParagraphText(builder, text, style, context);
}

/**
 * @brief Leave ordinary text blocks without attachments.
 * @param canvas Clipped paint canvas.
 * @param paragraph Displayed shape.
 * @param first Inclusive display offset.
 * @param last Exclusive display offset.
 * @param origin Local block origin.
 */
void TextField::PaintEditorAttachments(
    SkCanvas&   canvas,
    Paragraph&  paragraph,
    std::size_t first,
    std::size_t last,
    SkPoint     origin) {
    static_cast<void>(canvas);
    static_cast<void>(paragraph);
    static_cast<void>(first);
    static_cast<void>(last);
    static_cast<void>(origin);
}

/**
 * @brief Leave the plain editor's history entries without presentation callbacks.
 * @param first First committed UTF-16 offset.
 * @param count Number of affected units.
 * @return Empty callback.
 */
std::function<void()> TextField::CaptureEditPresentation(std::size_t first, std::size_t count) {
    static_cast<void>(first);
    static_cast<void>(count);
    return {};
}

/**
 * @brief Capture an undo entry before applying a format-only change.
 * @param first Start of the committed range.
 * @param count Number of affected UTF-16 code units.
 */
void TextField::RecordPresentationEdit(std::size_t first, std::size_t count) {
    auto restore = CaptureEditPresentation(first, count);
    if (!restore) {
        return;
    }
    undo_.push_back(
        {.restore_presentation_ = std::move(restore),
         .offset_               = first,
         .erase_count_          = count,
         .anchor_               = edit_.anchor_,
         .caret_                = edit_.caret_,
         .presentation_only_    = true});
    if (undo_.size() > kUndoLimit) {
        undo_.pop_front();
    }
    redo_.clear();
}

/**
 * @brief Plain text fields have no additional presentation to reset.
 */
void TextField::OnCommittedTextReset() noexcept {
}

/**
 * @brief Plain fields have no formatting context between paragraphs.
 * @param offset Start of the requested block in committed UTF-16 text.
 * @return Empty context.
 */
std::u16string_view TextField::GetParagraphContext(std::size_t offset) const {
    static_cast<void>(offset);
    return {};
}

/**
 * @brief Refresh the candidate and caret after an operation that leaves display text unchanged.
 */
void TextField::InvalidateSelection() noexcept {
    scroll_motion_.Cancel();
    ++revision_;
    surrounding_context_.reset();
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
 * @brief Reset the candidate's state without invalidating the layout.
 * @return True when a candidate was cleared.
 */
bool TextField::ClearMarkedText() noexcept {
    if (marked_.empty()) {
        return false;
    }
    marked_.clear();
    marked_anchor_       = 0;
    marked_caret_        = 0;
    marked_caret_hidden_ = false;
    return true;
}

/**
 * @brief Drop preedit state and repaint the committed value.
 */
void TextField::CancelTextComposition() noexcept {
    if (!ClearMarkedText()) {
        return;
    }
    if (use_block_layout_ && block_layout_->HasPreedit()) {
        block_layout_->ClearPreedit();
        display_length_ = edit_.text_.size();
        InvalidateSelection();
    } else {
        InvalidateText();
    }
}

/**
 * @brief Emit the committed edit while preserving password privacy.
 */
void TextField::NotifyChanged() {
    const auto splice = std::exchange(pending_splice_, std::nullopt);
    if (splice) {
        const auto [first, erased, inserted] = *splice;
        OnEditorTextChanged(first, erased, inserted);
    }
    const auto callback = changed_;
    if (HasEventSubscriber(kTextChangedEvent)) {
        ViewEvent::Value payload;
        if (input_type_ != InputType::PASSWORD) {
            payload = GetText();
        }
        if (!EmitEvent(kTextChangedEvent, std::move(payload))) {
            return;
        }
    }
    if (callback) {
        (*callback)(*this);
    }
}

/**
 * @brief Use the legacy source context when a formatter has no range-specific cache key.
 * @param source Offset of the block in committed text.
 * @param first Start in displayed text.
 * @param last Exclusive end in displayed text.
 * @return Borrowed cache context.
 */
std::u16string_view
TextField::GetEditorShapeContext(std::size_t source, std::size_t first, std::size_t last) const {
    static_cast<void>(first);
    static_cast<void>(last);
    return GetParagraphContext(source);
}

/**
 * @brief Leave selection change dispatch to the derived rich editor.
 */
void TextField::OnEditorSelectionChanged() {
}

/**
 * @brief Leave typed rich splice notification to specialized editors.
 * @param first Start of the edit.
 * @param erased Removed units.
 * @param inserted Inserted units.
 */
void TextField::OnEditorTextChanged(std::size_t first, std::size_t erased, std::size_t inserted) {
    static_cast<void>(first);
    static_cast<void>(erased);
    static_cast<void>(inserted);
}

/**
 * @brief Ordinary text fields share one paragraph style.
 * @return False when layout can group neighboring hard lines.
 */
bool TextField::UsesHardLineLayout() const noexcept {
    return false;
}

/**
 * @brief Keep regular text and rich paragraphs intact across soft wraps.
 * @return False unless a source editor explicitly opts into bounded shaping.
 */
bool TextField::ChunksLongLines() const noexcept {
    return false;
}

/**
 * @brief Preserve the default paragraph style for ordinary editors.
 * @param style Inherited Skia style.
 * @param source Block start in committed offsets.
 * @return Zero custom indentation.
 */
float TextField::ConfigureEditorParagraph(ParagraphStyle& style, std::size_t source) const {
    static_cast<void>(style);
    static_cast<void>(source);
    return 0;
}

/**
 * @brief Shape the display string with native font fallback and ICU segmentation.
 * @param width Available logical width before line wrapping.
 */
void TextField::LayoutText(float width) const {
    const auto direction = GetWritingDirection();
    if ((paragraph_.Get() || use_block_layout_) && width == text_width_ &&
        paragraph_direction_ == direction) {
        return;
    }
    const auto lineOffset = [&] {
        if (multiline_ || (!center_line_ && direction != YGDirectionRTL)) {
            return 0.f;
        }
        const float spare = std::max(0.f, width - paragraph_.Get()->getLongestLine() - 1);
        return center_line_ ? spare * .5f : spare;
    };
    constexpr float kSingleLineWidth = 1048576.f;
    const float     layoutWidth      = multiline_ ? width : std::max(width, kSingleLineWidth);
    if (paragraph_.Get() && paragraph_direction_ == direction) {
        if (multiline_ || layoutWidth != std::max(text_width_, kSingleLineWidth)) {
            paragraph_.Layout(layoutWidth);
        }
        alignment_x_ = lineOffset();
        text_width_  = width;
        return;
    }
    if (use_block_layout_ && paragraph_direction_ == direction && block_layout_->Reflow(width)) {
        text_width_ = width;
        return;
    }
    paragraph_.Reset();
    use_block_layout_    = false;
    paragraph_direction_ = direction;
    text_width_          = width;
    std::u16string ownedDisplay;
    const auto*    display = &edit_.text_;
    if (input_type_ == InputType::PASSWORD) {
        ownedDisplay.assign(GetGraphemeBreaks().size() - 1, u'\u2022');
        display = &ownedDisplay;
    } else if (marked_.empty() && !focused_ && !inactive_caption_.empty()) {
        display = &inactive_caption_;
    } else if (!marked_.empty()) {
        ownedDisplay = edit_.text_;
        ownedDisplay.replace(
            marked_range_.first, marked_range_.second - marked_range_.first, marked_);
        display = &ownedDisplay;
    }
    display_length_        = display->size();
    const bool placeholder = display->empty() && !placeholder_.empty();
    TextStyle  textStyle;
    textStyle.setFontSize(font_size_);
    textStyle.setColor(
        placeholder ? placeholder_color_.value_or(SkColorSetA(text_color_, 110)) : text_color_);
    Detail::ApplyTextAppearance(textStyle, appearance_.get());
    sk_sp<FontCollection> explicitFonts;
    if (!multiline_ && single_line_face_ && !placeholder) {
        explicitFonts = Detail::MakeFaceFonts(textStyle, single_line_face_);
    }
    if (!multiline_ && !cap_height_) {
        cap_height_ = Detail::GetTextCapHeight(textStyle);
    }
    ParagraphStyle style;
    style.setTextStyle(textStyle);
    const bool rtl = direction == YGDirectionRTL;
    style.setTextDirection(rtl ? TextDirection::kRtl : TextDirection::kLtr);
    style.setTextAlign(rtl && multiline_ ? TextAlign::kRight : TextAlign::kLeft);
    alignment_x_         = 0;
    const bool hardLines = UsesHardLineLayout();
    if (multiline_ && !placeholder &&
        (hardLines || display->size() >= Detail::kLargeEditorTextLength)) {
        if (!block_layout_) {
            block_layout_ = std::make_unique<Detail::TextBlockLayout>(
                [this](
                    ParagraphBuilder&     builder,
                    const std::u16string& text,
                    const TextStyle&      style,
                    std::u16string_view   context,
                    std::size_t first) { AppendEditorText(builder, text, style, context, first); },
                [this](std::size_t offset, std::size_t first, std::size_t last) {
                    if (!marked_.empty() && !block_layout_->HasPreedit() &&
                        offset >= marked_range_.first) {
                        const auto displayEnd = marked_range_.first + marked_.size();
                        offset = offset >= displayEnd ? offset - displayEnd + marked_range_.second
                                                      : marked_range_.first;
                    }
                    return GetEditorShapeContext(offset, first, last);
                },
                [this](ParagraphStyle& paragraph, std::size_t offset) {
                    if (!marked_.empty() && !block_layout_->HasPreedit() &&
                        offset >= marked_range_.first) {
                        const auto displayEnd = marked_range_.first + marked_.size();
                        offset = offset >= displayEnd ? offset - displayEnd + marked_range_.second
                                                      : marked_range_.first;
                    }
                    return ConfigureEditorParagraph(paragraph, offset);
                });
        }
        if (block_layout_->Prepare(*display, width, style, hardLines, ChunksLongLines())) {
            use_block_layout_ = true;
            return;
        }
    }
    block_layout_.reset();
    auto builder = ParagraphBuilder::make(
        style,
        explicitFonts ? explicitFonts
                      : Detail::GetTextFonts(display->size() < Detail::kLargeEditorTextLength),
        Detail::GetTextUnicode());
    if (!builder) {
        return;
    }
    if (placeholder) {
        builder->addText(placeholder_);
    } else {
        AppendEditorText(*builder, *display, textStyle, {}, 0);
    }
    paragraph_.Reset(builder->Build());
    paragraph_.Layout(layoutWidth);
    alignment_x_ = lineOffset();
}

/**
 * @brief Read the current height of shaped and estimated text.
 * @return Logical text extent.
 */
float TextField::GetTextHeight() const noexcept {
    if (use_block_layout_) {
        return block_layout_->GetHeight();
    }
    auto* paragraph = paragraph_.Get();
    return paragraph ? paragraph->getHeight() : 0;
}

/**
 * @brief Compute the geometry of the next frame using the current editor state.
 * @param bounds Last resolved bounds in editor-local logical pixels.
 * @param exactCaret True to resolve an explicit native caret query even outside the viewport.
 * @return Candidate placement and the scroll offset that paint will commit.
 */
Detail::TextFieldGeometry TextField::ResolveTextGeometry(const SkRect& bounds, bool exactCaret)
    const {
    const auto viewport = GetTextViewport(bounds);
    if (viewport.isEmpty()) {
        return {};
    }
    LayoutText(viewport.width());
    if (!paragraph_.Get() && !use_block_layout_) {
        return {};
    }

    const auto index        = marked_.empty() || input_type_ == InputType::PASSWORD
                                  ? GetDisplayOffset(edit_.caret_)
                                  : marked_range_.first + marked_caret_;
    const bool revealCaret  = focused_ && reveal_caret_;
    const bool resolveCaret = focused_ && (exactCaret || revealCaret || !use_block_layout_);
    auto       caret        = resolveCaret ? GetCaret(index) : SkRect::MakeEmpty();
    auto       scroll       = scroll_;
    const auto reveal       = [&] {
        /*
         * Preview the scroll so an immediate native query sees the same point as the next paint.
         */
        if (caret.left() < scroll.x()) {
            scroll.fX = caret.left();
        } else if (caret.right() - scroll.x() > viewport.width()) {
            scroll.fX = caret.right() - viewport.width();
        }
        if (caret.top() < scroll.y() || caret.height() >= viewport.height()) {
            scroll.fY = caret.top();
        } else if (caret.bottom() - scroll.y() > viewport.height()) {
            scroll.fY = caret.bottom() - viewport.height();
        }
        if (use_block_layout_) {
            scroll.fY =
                std::clamp(scroll.y(), 0.f, std::max(0.f, GetTextHeight() - viewport.height()));
        }
    };
    if (revealCaret) {
        reveal();
    }
    if (use_block_layout_) {
        for (;;) {
            const auto requestedY = scroll.y();
            scroll.fY             = block_layout_->PrepareViewport(requestedY, viewport.height());
            if (!resolveCaret) {
                break;
            }
            caret = GetCaret(index);
            if (!revealCaret) {
                break;
            }
            const auto preparedY = scroll.y();
            reveal();
            if (scroll.y() == preparedY || scroll.y() == requestedY) {
                break;
            }

            /*
             * A measured block can shift the caret into a new viewport. Measure that viewport
             * before committing the scroll so paint does not move the caret after positioning it.
             */
        }
    }

    if (vertical_scrollbar_ && multiline_ && !use_block_layout_) {
        scroll.fY = std::clamp(scroll.y(), 0.f, std::max(0.f, GetTextHeight() - viewport.height()));
    }
    const auto origin =
        SkPoint::Make(viewport.left() + alignment_x_ - scroll.x(), GetTextOriginY(scroll.y()));

    /*
     * Scrolling can leave the caret in an oversized paragraph far from the visible blocks.
     */
    if (focused_ && !resolveCaret &&
        block_layout_->IsBlockVisible(
            index, viewport.top() - origin.y(), viewport.bottom() - origin.y())) {
        caret = GetCaret(index);
    }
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
    return multiline_ ? kInset : IsCenteredSingleLine() ? kSingleLineVerticalInset : 4.f;
}

/**
 * @brief Reserve a gutter and standard insets before clipping or wrapping text.
 * @param bounds Element-local content bounds.
 * @return Text viewport in element-local coordinates.
 */
SkRect TextField::GetTextViewport(const SkRect& bounds) const noexcept {
    auto viewport = bounds.makeInset(kInset, GetTextInsetY());
    viewport.fLeft += GetTextGutterWidth();
    if (vertical_scrollbar_ && multiline_) {
        viewport.fRight -= kScrollbarGap + kScrollbarWidth;
    }
    return viewport;
}

/**
 * @brief Put the rail inside the editor padding, beside the reserved right edge.
 * @param viewport Text clip in local logical pixels.
 * @return Track rectangle, or an empty rectangle when hidden.
 */
SkRect TextField::GetScrollbarTrack(const SkRect& viewport) const noexcept {
    if (!vertical_scrollbar_ || !multiline_ || viewport.isEmpty()) {
        return SkRect::MakeEmpty();
    }
    return SkRect::MakeXYWH(
        viewport.right() + kScrollbarGap, viewport.top(), kScrollbarWidth, viewport.height());
}

/**
 * @brief Use one origin for painting, selection, hit testing and input-method coordinates.
 * @param scrollY Vertical scroll distance in logical pixels.
 * @return Vertical origin in editor-local logical pixels.
 */
float TextField::GetTextOriginY(float scrollY) const noexcept {
    const float inset     = GetTextInsetY();
    const float alignment = vertical_alignment_.value_or(multiline_ ? 0.f : .5f);
    if (alignment == 0 || (!paragraph_.Get() && !use_block_layout_)) {
        return inset - scrollY;
    }
    const auto blockHeight = std::max(GetTextHeight(), font_size_ * kCaretHeightScale);
    const auto height      = GetBounds().height();
    const auto spare       = height - 2 * inset - blockHeight;
    if (spare <= 0) {
        return inset - scrollY;
    }
    if (IsCenteredSingleLine() && cap_height_ && paragraph_.Get()) {
        const auto baseline = paragraph_.Get()->getAlphabeticBaseline();
        if (std::isfinite(baseline) && baseline > 0) {
            /*
             * Align the typeface's cap band, which remains stable as the user edits the string.
             */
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
    const auto height    = font_size_ * kCaretHeightScale;
    const auto width     = block_caret_ ? std::max(1.f, font_size_ * .6f) : caret_width_;
    const auto block     = use_block_layout_
                               ? block_layout_->GetBlockAt(index)
                               : Detail::TextBlockLayout::Block{&paragraph_, 0, display_length_, 0};
    auto*      paragraph = block.paragraph_ ? block.paragraph_->Get() : nullptr;
    if (!paragraph || block.first_ == block.last_) {
        const auto x = paragraph_direction_ == YGDirectionRTL
                           ? std::max(0.f, text_width_ - alignment_x_ - width)
                           : 0.f;
        return SkRect::MakeXYWH(x + block.left_, block.top_, width, height);
    }
    index            = std::clamp(index, block.first_, block.last_) - block.first_;
    const bool after = index == block.last_ - block.first_;

    /*
     * A one-code-unit selection can cut a surrogate pair or a joined emoji cluster.
     */
    Paragraph::GlyphInfo glyph;
    if (paragraph->getGlyphInfoAtUTF16Offset(after ? index - 1 : index, &glyph)) {
        const auto& bounds     = glyph.fGraphemeLayoutBounds;
        const bool  forward    = glyph.fDirection == TextDirection::kLtr;
        const auto  caretWidth = block_caret_ && !after ? std::max(1.f, bounds.width()) : width;

        /*
         * A block occupies the cell at the insertion point, or the empty cell after the text.
         */
        auto x = after == forward ? bounds.right() : bounds.left();
        if (block_caret_ && !forward) {
            x -= caretWidth;
        }
        return SkRect::MakeXYWH(
            x + block.left_,
            bounds.top() + block.top_,
            caretWidth,
            std::max(height, bounds.height()));
    }
    return SkRect::MakeXYWH(
        block.left_, block.top_ + std::max(0.f, paragraph->getHeight() - height), width, height);
}

/**
 * @brief Resolve pointer location to a committed caret position.
 * @param x Element-local horizontal input.
 * @param y Element-local vertical input.
 * @return Closest committed UTF-16 grapheme boundary.
 */
std::size_t TextField::HitIndex(float x, float y) const {
    y -= GetTextOriginY(scroll_.y());
    const auto block     = use_block_layout_
                               ? block_layout_->GetBlockAtY(y)
                               : Detail::TextBlockLayout::Block{&paragraph_, 0, display_length_, 0};
    auto*      paragraph = block.paragraph_ ? block.paragraph_->Get() : nullptr;
    if (!paragraph || block.first_ == block.last_) {
        return block.first_;
    }
    const auto glyph = paragraph->getGlyphPositionAtCoordinate(
        x - kInset - GetTextGutterWidth() - alignment_x_ + scroll_.x() - block.left_,
        y - block.top_);
    const auto index = block.first_ + static_cast<std::size_t>(std::max(0, glyph.position));
    if (input_type_ == InputType::PASSWORD) {
        const auto& breaks = GetGraphemeBreaks();
        return breaks[std::min(index, breaks.size() - 1)];
    }
    return AlignOffset(index);
}

/**
 * @brief Identify TextField to native accessibility clients.
 * @return The semantic role for this control.
 */
AccessibilityRole TextField::GetAccessibilityRole() const noexcept {
    return input_type_ == InputType::PASSWORD ? AccessibilityRole::PASSWORD_FIELD
           : multiline_                       ? AccessibilityRole::TEXT_AREA
                                              : AccessibilityRole::TEXT_FIELD;
}

/**
 * @brief Describe the control using its current displayed text or state.
 * @param node Snapshot receiving the exposed values.
 */
void TextField::DescribeAccessibility(AccessibilityNode& node) const {
    node.name_ = Detail::ToUtf8(placeholder_);
    if (input_type_ != InputType::PASSWORD) {
        node.text_ =
            AccessibilityText{edit_.text_.size(), std::minmax(edit_.anchor_, edit_.caret_)};
        if (node.query_ == AccessibilityQuery::FULL) {
            node.value_ = GetText();
        }
    }
}

/**
 * @brief Read a substring of the public committed value without shaping or converting the document.
 * @param first First UTF-16 code unit to read.
 * @param count UTF-16 length of the span.
 * @return Owned UTF-16 span, or no value if the editor is private or the range is invalid.
 */
std::optional<std::u16string> TextField::ReadAccessibilityText(std::size_t first, std::size_t count)
    const {
    if (input_type_ == InputType::PASSWORD || first > edit_.text_.size() ||
        count > edit_.text_.size() - first) {
        return {};
    }
    return edit_.text_.substr(first, count);
}

/**
 * @brief Move a committed endpoint through the temporary input method replacement.
 * @param offset Committed UTF-16 position.
 * @param trailing True for the exclusive end of a range.
 * @return The displayed endpoint.
 */
std::size_t TextField::GetAccessibilityDisplayOffset(std::size_t offset, bool trailing)
    const noexcept {
    if (marked_.empty() || offset < marked_range_.first ||
        (trailing && offset == marked_range_.first)) {
        return offset;
    }
    const auto displayEnd = marked_range_.first + marked_.size();
    if (offset >= marked_range_.second) {
        return displayEnd + (offset - marked_range_.second);
    }
    return trailing ? displayEnd : marked_range_.first;
}

/**
 * @brief Map the visible part of a committed range to the current editor viewport.
 * @param first First UTF-16 code unit in the range.
 * @param count UTF-16 length, or zero for an insertion point.
 * @return Visible editor-local geometry when the range is valid and public.
 */
std::optional<SkRect> TextField::ReadAccessibilityTextBounds(std::size_t first, std::size_t count)
    const {
    if (input_type_ == InputType::PASSWORD || first > edit_.text_.size() ||
        count > edit_.text_.size() - first || (!focused_ && !inactive_caption_.empty())) {
        return {};
    }
    const auto bounds = GetBounds();
    const auto geometry =
        ResolveTextGeometry(SkRect::MakeWH(bounds.width(), bounds.height()), false);
    if (geometry.viewport_.isEmpty()) {
        return {};
    }

    const auto start  = GetAccessibilityDisplayOffset(first, false);
    const auto top    = geometry.viewport_.top() - geometry.origin_.y();
    const auto bottom = geometry.viewport_.bottom() - geometry.origin_.y();
    if (count == 0) {
        if (use_block_layout_ && !block_layout_->IsBlockVisible(start, top, bottom)) {
            return {};
        }
        auto caret = GetCaret(start).makeOffset(geometry.origin_.x(), geometry.origin_.y());
        if (IsCenteredSingleLine()) {
            const auto height =
                std::min(font_size_ * kCaretHeightScale, geometry.viewport_.height());
            caret = SkRect::MakeXYWH(
                caret.left(), geometry.viewport_.centerY() - height / 2, caret.width(), height);
        }
        return caret.intersect(geometry.viewport_) ? std::optional{caret} : std::nullopt;
    }

    const auto end     = GetAccessibilityDisplayOffset(first + count, true);
    auto       result  = SkRect::MakeEmpty();
    const auto collect = [&](Detail::TextBlockLayout::Block block) {
        auto* paragraph = block.paragraph_ ? block.paragraph_->Get() : nullptr;
        if (!paragraph || start >= block.last_ || end <= block.first_) {
            return;
        }
        const auto [begin, limit] = Detail::GetVisibleSelectionRange(
            *paragraph,
            std::max(start, block.first_) - block.first_,
            std::min(end, block.last_) - block.first_,
            top - block.top_,
            bottom - block.top_);
        for (const auto& box : paragraph->getRectsForRange(
                 begin, limit, RectHeightStyle::kMax, RectWidthStyle::kTight)) {
            auto visible = box.rect.makeOffset(
                geometry.origin_.x() + block.left_, geometry.origin_.y() + block.top_);
            if (visible.intersect(geometry.viewport_)) {
                result.join(visible);
            }
        }
    };
    if (use_block_layout_) {
        block_layout_->Visit(top, geometry.viewport_.height(), collect);
    } else {
        collect({&paragraph_, 0, display_length_, 0});
    }
    return result.isEmpty() ? std::nullopt : std::optional{result};
}

/**
 * @brief Use current wrapped lines while reporting offsets into the committed value.
 * @param query Whether to resolve a line number or a UTF-16 offset.
 * @param position Zero-based value for the requested query.
 * @return Visual line with its committed UTF-16 range.
 */
std::optional<AccessibilityTextLine> TextField::ReadAccessibilityTextLine(
    AccessibilityTextLineQuery query,
    std::size_t                position) const {
    if (input_type_ == InputType::PASSWORD || (!focused_ && !inactive_caption_.empty()) ||
        position > edit_.text_.size() +
                       (query == AccessibilityTextLineQuery::NUMBER ? marked_.size() : 0)) {
        return {};
    }
    if (edit_.text_.empty() && marked_.empty()) {
        return position == 0 ? std::optional{AccessibilityTextLine{0, 0, 0}} : std::nullopt;
    }
    const auto viewport = GetLocalTextViewport();
    if (viewport.isEmpty()) {
        return {};
    }
    LayoutText(viewport.width());
    const auto display = query == AccessibilityTextLineQuery::OFFSET
                             ? GetAccessibilityDisplayOffset(position, false)
                             : position;
    auto       line    = use_block_layout_ ? block_layout_->GetVisualLine(query, display)
                                           : paragraph_.GetVisualLine(query, display, display_length_);
    if (line && !marked_.empty()) {
        /*
         * Consecutive visual lines through one candidate can share a committed boundary.
         */
        const auto displayEnd = marked_range_.first + marked_.size();
        const auto committed  = [&](std::size_t offset) {
            if (offset <= marked_range_.first) {
                return offset;
            }
            return offset < displayEnd ? marked_range_.first
                                        : marked_range_.second + (offset - displayEnd);
        };
        line->first_ = committed(line->first_);
        line->last_  = committed(line->last_);
    }
    return line;
}

/**
 * @brief Align an assistive selection to complete graphemes and use normal navigation state.
 * @param first First UTF-16 code unit in the requested selection.
 * @param count UTF-16 selection length, or zero to move the insertion point.
 * @return True when the public editor accepted the range.
 */
bool TextField::SetAccessibilityTextSelection(std::size_t first, std::size_t count) {
    if (input_type_ == InputType::PASSWORD || first > edit_.text_.size() ||
        count > edit_.text_.size() - first) {
        return false;
    }
    const auto anchor = AlignOffset(first);
    const auto caret  = count == 0 ? anchor : AlignOffset(first + count, true);
    SetSelection(anchor, caret);
    return true;
}
}
