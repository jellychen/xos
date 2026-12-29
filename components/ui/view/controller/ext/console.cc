/**
 * @file console.cc
 * @brief Implements streamed scrollback and application command input.
 */

#include "console.h"

#include "../../attr/attributes.h"
#include "../../../backend/pointer-event.h"
#include "../container/list-view.h"
#include "console-input.h"
#include "../basic/label.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kEllipsis[]             = "…";
constexpr char kConsoleOutputText[]    = "Console output";
constexpr char kFalse[]                = "false";
constexpr char kLeft[]                 = "left";
constexpr char kBlock[]                = "block";
constexpr char kConsoleCommandText[]   = "Console command";
constexpr char kScrollbarPrefix[]      = "scrollbar-";
constexpr char kCrLf[]                 = "\r\n";
constexpr char kNewline[]              = "\n";
constexpr char kHorizontalWhitespace[] = " \t";
constexpr char kSpace[]                = " ";

/**
 * @brief Default values and palette entries.
 */
constexpr char kDefaultPrompt[]              = ">";
constexpr char kDefaultScrollbarThumbColor[] = "#646f7c";
constexpr char kDefaultScrollbarTrackColor[] = "#111318";
constexpr char kDefaultOutlineWidth[]        = "0";
constexpr char kDefaultTextColor[]           = "#e9edf2";
constexpr char kDefaultAccentColor[]         = "#86e3a4";
constexpr char kDefaultPlaceholderColor[]    = "#8d99a9";

/**
 * @brief Declarative property names.
 */
constexpr char kScrollbarThumbColorAttribute[] = "scrollbar-thumb-color";
constexpr char kScrollbarTrackColorAttribute[] = "scrollbar-track-color";
constexpr char kAccessibleNameAttribute[]      = "accessible-name";
constexpr char kWrapAttribute[]                = "wrap";
constexpr char kTextAlignAttribute[]           = "text-align";
constexpr char kOutlineWidthAttribute[]        = "outline-width";
constexpr char kTextColorAttribute[]           = "text-color";
constexpr char kAccentColorAttribute[]         = "accent-color";
constexpr char kPlaceholderColorAttribute[]    = "placeholder-color";
constexpr char kCaretStyleAttribute[]          = "caret-style";
constexpr char kFontFamilyAttribute[]          = "font-family";
constexpr char kFontSizeAttribute[]            = "font-size";
constexpr char kPromptAttribute[]              = "prompt";
constexpr char kMaxLinesAttribute[]            = "max-lines";
constexpr char kHistoryLimitAttribute[]        = "history-limit";
constexpr char kFollowTailAttribute[]          = "follow-tail";
constexpr char kOutputColorAttribute[]         = "output-color";
constexpr char kPromptColorAttribute[]         = "prompt-color";
constexpr char kInputColorAttribute[]          = "input-color";
constexpr char kPlaceholderAttribute[]         = "placeholder";
constexpr char kSmoothScrollingAttribute[]     = "smooth-scrolling";
constexpr char kScrollbarAttribute[]           = "scrollbar";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kCommandEvent[] = "command";

/**
 * @brief Default desktop monospace family.
 */

#if defined(__APPLE__)
constexpr auto kMonospace = "Menlo";
#elif defined(_WIN32)
constexpr auto kMonospace = "Consolas";
#else
constexpr auto kMonospace = "DejaVu Sans Mono";
#endif

/**
 * @brief Background behind scrollback and the transparent prompt row.
 */
constexpr auto kBackground = SkColorSetRGB(17, 19, 24);

/**
 * @brief Logical padding to the left of both output and prompt.
 */
constexpr float kLeftInset = 12;

/**
 * @brief Logical padding above the transcript and below its final prompt.
 */
constexpr float kVerticalInset = 10;

/**
 * @brief Maximum UTF-8 bytes shaped for a clipped, unwrapped output row.
 */
constexpr std::size_t kPaintLineBytes = 4096;

/**
 * @brief Parse a non-negative count with no trailing characters.
 * @param value Decimal attribute value.
 * @return Number if representable, or an empty optional.
 */
std::optional<std::size_t> ParseCount(std::string_view value) {
    if (value.empty()) {
        return std::nullopt;
    }
    std::size_t count  = 0;
    const auto* end    = value.data() + value.size();
    const auto  parsed = std::from_chars(value.data(), end, count);
    if (parsed.ec == std::errc{} && parsed.ptr == end) {
        return count;
    }
    return std::nullopt;
}

/**
 * @brief Limit shaping work for lines wider than a desktop viewport.
 * @param row View recycled for the visible line.
 * @param text Complete UTF-8 output line.
 */
void SetOutputRowText(Label& row, std::string_view text) {
    if (text.size() <= kPaintLineBytes) {
        row.SetText(text);
        return;
    }
    auto end = kPaintLineBytes;

    /*
     * Keep the complete text in scrollback and avoid splitting a UTF-8 character in the preview.
     */
    while (end != 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
        --end;
    }
    row.SetText(std::string(text.substr(0, end)) + kEllipsis);
}

}

/**
 * @brief Set up a transcript with a prompt that shares its scroll position.
 */
ConsoleView::ConsoleView()
    : ElementGroup(true),
      output_(std::make_shared<ListView>()),
      command_row_(std::make_shared<ElementGroup>()),
      prompt_(std::make_shared<Label>(kDefaultPrompt)),
      input_(std::make_shared<Detail::ConsoleInput>()),
      font_family_(kMonospace) {
    SetBackground(kBackground);
    SetClipToOutline(true);

    output_->SetClipToOutline(true);
    output_->SetRowHeight(row_height_);
    output_->SetEndInset(row_height_ + kVerticalInset);
    output_->EditLayout([](YGNodeRef node) {
        YGNodeStyleSetDirection(node, YGDirectionLTR);
        YGNodeStyleSetFlexGrow(node, 1);
        YGNodeStyleSetFlexShrink(node, 1);
        YGNodeStyleSetMinHeight(node, 0);
        YGNodeStyleSetMargin(node, YGEdgeLeft, kLeftInset);
        YGNodeStyleSetMargin(node, YGEdgeTop, kVerticalInset);
    });
    output_->SetAttribute(kScrollbarThumbColorAttribute, kDefaultScrollbarThumbColor);
    output_->SetAttribute(kScrollbarTrackColorAttribute, kDefaultScrollbarTrackColor);
    output_->SetAttribute(kAccessibleNameAttribute, kConsoleOutputText);
    output_->SetAccessibleRows(
        [this](std::size_t index) { return std::string(ReadPublishedLine(index)); });
    AddChild(output_);

    /*
     * Keeping the editor outside the recycled row model preserves focus and native composition.
     */
    command_row_->SetClipToOutline(true);
    command_row_->EditLayout([](YGNodeRef node) {
        YGNodeStyleSetDirection(node, YGDirectionLTR);
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(node, YGEdgeLeft, kLeftInset);
        YGNodeStyleSetPosition(node, YGEdgeRight, kLeftInset);
        YGNodeStyleSetPosition(node, YGEdgeTop, kVerticalInset);
        YGNodeStyleSetFlexDirection(node, YGFlexDirectionRow);
        YGNodeStyleSetAlignItems(node, YGAlignCenter);
    });
    prompt_->SetAttribute(kWrapAttribute, kFalse);
    prompt_->SetAttribute(kTextAlignAttribute, kLeft);
    prompt_->SetClipToOutline(true);
    prompt_->EditLayout([](YGNodeRef node) { YGNodeStyleSetMaxWidthPercent(node, 75); });
    prompt_->SetTextColor(SkColorSetRGB(134, 227, 164));
    command_row_->AddChild(prompt_);

    input_->SetBackground(SK_ColorTRANSPARENT);
    input_->SetAttribute(kOutlineWidthAttribute, kDefaultOutlineWidth);
    input_->SetAttribute(kTextColorAttribute, kDefaultTextColor);
    input_->SetAttribute(kAccentColorAttribute, kDefaultAccentColor);
    input_->SetAttribute(kPlaceholderColorAttribute, kDefaultPlaceholderColor);
    input_->SetAttribute(kCaretStyleAttribute, kBlock);
    input_->SetAttribute(kAccessibleNameAttribute, kConsoleCommandText);
    input_->EditLayout([](YGNodeRef node) {
        YGNodeStyleSetFlexGrow(node, 1);
        YGNodeStyleSetFlexShrink(node, 1);
        YGNodeStyleSetMinWidth(node, 0);
    });
    input_->SetShortcutHandler([this](TextCommand command) { return HandleShortcut(command); });
    input_->SetBeforeEdit([this] {
        if (output_->GetScrollOffset() < output_->GetScrollLimit() ||
            output_->IsScrollAnimating()) {
            output_->ScrollToIndex(published_count_);
        }
    });
    command_row_->AddChild(input_);
    AddChild(command_row_);
    SetConsoleFont(kFontFamilyAttribute, font_family_);
    SetConsoleFont(kFontSizeAttribute, font_size_);
}

/**
 * @brief Remove borrowed callbacks before the list or editor can outlive this view.
 */
ConsoleView::~ConsoleView() {
    input_->SetShortcutHandler({});
    input_->SetBeforeEdit({});
    output_->SetAccessibleRows({});
    output_->SetItems(0, {}, {});
}

/**
 * @brief Apply console settings using the same attribute path as XML themes.
 * @param name Console or inherited attribute name.
 * @param value Attribute token.
 * @return True if the attribute was applied.
 */
bool ConsoleView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "accessibility-label") {
        return output_->SetAttribute(name, value);
    }
    if (name == kPromptAttribute) {
        SetPrompt(value);
        return true;
    }
    if (name == kMaxLinesAttribute || name == kHistoryLimitAttribute) {
        const auto count = ParseCount(value);
        if (!count) {
            return false;
        }
        if (name == kMaxLinesAttribute) {
            return SetScrollbackLimit(*count);
        }
        SetHistoryLimit(*count);
        return true;
    }
    if (name == kFollowTailAttribute) {
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        SetFollowTail(*enabled);
        return true;
    }
    if (name == kFontFamilyAttribute || name == kFontSizeAttribute) {
        return SetConsoleFont(name, value);
    }
    if (name == kOutputColorAttribute) {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        if (output_color_ != *color) {
            output_color_ = *color;
            reset_rows_   = true;
            RequestOutputUpdate();
        }
        return true;
    }
    if (name == kPromptColorAttribute) {
        return prompt_->SetAttribute(kTextColorAttribute, value);
    }
    if (name == kInputColorAttribute) {
        return input_->SetAttribute(kTextColorAttribute, value);
    }
    if (name == kPlaceholderAttribute || name == kPlaceholderColorAttribute ||
        name == kAccentColorAttribute) {
        return input_->SetAttribute(name, value);
    }
    if (name == kCaretStyleAttribute) {
        return input_->SetAttribute(name, value);
    }
    if (name == kSmoothScrollingAttribute || name == kScrollbarAttribute ||
        name.starts_with(kScrollbarPrefix)) {
        return output_->SetAttribute(name, value);
    }
    return ElementGroup::SetAttribute(name, value);
}

/**
 * @brief Append UTF-8 chunks and recognize line separators split across writes.
 * @param text Bytes to append to the transcript.
 */
void ConsoleView::AppendOutput(std::string_view text) {
    if (text.empty()) {
        return;
    }
    do {
        if (pending_return_ && text.front() != '\n') {
            /*
             * Progress output using CR reuses its existing row.
             */
            lines_.back().clear();
            refresh_last_ = refresh_last_ || lines_.size() == published_count_ - evicted_rows_;
        }
        pending_return_ = false;

        const auto end   = text.find_first_of(kCrLf);
        const auto chunk = text.substr(0, end);
        if (!line_open_) {
            lines_.emplace_back(chunk);
            line_open_ = true;
            TrimOutput();
        } else if (!chunk.empty()) {
            lines_.back().append(chunk);
            refresh_last_ = refresh_last_ || lines_.size() == published_count_ - evicted_rows_;
        }
        if (end == std::string_view::npos) {
            break;
        }
        pending_return_ = text[end] == '\r';
        line_open_      = pending_return_;
        text.remove_prefix(end + 1);
    } while (!text.empty());
    RequestOutputUpdate();
}

/**
 * @brief Terminate a write with a line feed.
 * @param text Output to append before the separator.
 */
void ConsoleView::AppendLine(std::string_view text) {
    AppendOutput(text);
    AppendOutput(kNewline);
}

/**
 * @brief Drop all scrollback and reset the stream parser.
 */
void ConsoleView::ClearOutput() {
    lines_.clear();
    evicted_rows_   = published_count_;
    line_open_      = false;
    pending_return_ = false;
    reset_rows_     = true;
    RequestOutputUpdate();
}

/**
 * @brief Set a new scrollback limit and apply it immediately to retained data.
 * @param count Positive row limit within ListView's supported range.
 * @return True if count was accepted.
 */
bool ConsoleView::SetScrollbackLimit(std::size_t count) {
    if (count == 0 || count > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) {
        return false;
    }
    scrollback_limit_ = count;
    if (lines_.size() > count) {
        TrimOutput();
        RequestOutputUpdate();
    }
    return true;
}

/**
 * @brief Count the lines in current scrollback.
 * @return Retained line count.
 */
std::size_t ConsoleView::GetOutputLineCount() const noexcept {
    return lines_.size();
}

/**
 * @brief Borrow a line from the scrollback.
 * @param index Zero-based retained output index.
 * @return The line, or an empty optional when there is no such row.
 */
std::optional<std::string_view> ConsoleView::GetOutputLine(std::size_t index) const noexcept {
    if (index < lines_.size()) {
        return lines_[index];
    }
    return std::nullopt;
}

/**
 * @brief Change how the viewport responds to incoming output.
 * @param enabled True to resume following output from the bottom.
 */
void ConsoleView::SetFollowTail(bool enabled) {
    follow_tail_ = enabled;
    if (enabled) {
        ScrollToBottom();
    } else {
        seek_tail_ = false;

        /*
         * ListView retains an unclamped requested target when asked to seek beyond its tail.
         */
        output_->ScrollTo(output_->GetScrollOffset());
    }
}

/**
 * @brief Request an explicit scroll to the bottom in frame preparation.
 */
void ConsoleView::ScrollToBottom() {
    seek_tail_ = true;
    RequestOutputUpdate();
}

/**
 * @brief Change the visible and echoed command prompt.
 * @param prompt UTF-8 prompt prefix.
 */
void ConsoleView::SetPrompt(std::string_view prompt) {
    prompt_->SetText(prompt);
}

/**
 * @brief Assign the editor value and return to draft mode.
 * @param text Single-line UTF-8 command.
 * @return True when the editor accepted the text.
 */
bool ConsoleView::SetCommandText(std::string_view text) {
    if (!input_->SetText(text)) {
        return false;
    }
    history_index_.reset();
    draft_.clear();
    return true;
}

/**
 * @brief Read the editor value outside the active native preedit.
 * @return Owned UTF-8 committed input.
 */
std::string ConsoleView::GetCommandText() const {
    return input_->GetText();
}

/**
 * @brief Adjust retained history capacity.
 * @param count Number of records to keep, with zero disabling history.
 */
void ConsoleView::SetHistoryLimit(std::size_t count) {
    history_limit_ = count;
    if (history_.size() > count) {
        history_index_.reset();
        draft_.clear();
        while (history_.size() > count) {
            history_.pop_front();
        }
    }
}

/**
 * @brief Forget prior commands and leave the editable text in place.
 */
void ConsoleView::ClearHistory() {
    history_.clear();
    history_index_.reset();
    draft_.clear();
}

/**
 * @brief Replace the receiver of submitted commands.
 * @param handler Callback invoked on the UI thread.
 */
void ConsoleView::SetOnCommand(CommandHandler handler) {
    on_command_ = handler ? std::make_shared<CommandHandler>(std::move(handler)) : nullptr;
}

/**
 * @brief Deliver a real command to the host after echoing it in scrollback.
 * @return True when a nonblank command was submitted.
 */
bool ConsoleView::SubmitCommand() {
    const auto command = GetCommandText();
    if (command.find_first_not_of(kHorizontalWhitespace) == std::string::npos) {
        return false;
    }

    /*
     * A command listener may remove or replace the root while it handles this event.
     */
    const auto retained = weak_from_this().lock();
    const auto handler  = on_command_;
    static_cast<void>(SetCommandText({}));
    if (history_limit_ != 0 && (history_.empty() || history_.back() != command)) {
        history_.push_back(command);
        if (history_.size() > history_limit_) {
            history_.pop_front();
        }
    }
    if (line_open_) {
        AppendOutput(kNewline);
    }
    const auto prompt = prompt_->GetText();
    AppendLine(prompt.empty() ? command : std::string(prompt) + kSpace + command);
    ScrollToBottom();
    if (EmitEvent(kCommandEvent, command) && handler) {
        (*handler)(command);
    }
    return true;
}

/**
 * @brief Return the input as the focus target for the console and its transcript.
 * @return Editable command input.
 */
Element* ConsoleView::GetProgrammaticFocusTarget() noexcept {
    return input_.get();
}

/**
 * @brief Flush an accumulated output burst as part of the native paint preparation.
 * @param timestamp Native frame time.
 * @return False because work ends once the latest transcript is published.
 */
bool ConsoleView::OnFrame(Window::Clock::time_point timestamp) {
    static_cast<void>(timestamp);
    if (output_pending_) {
        PublishOutput();
    }
    return false;
}

/**
 * @brief Keep paint, hit testing and IME geometry on the same scrolled prompt position.
 * @param child Direct child in the terminal surface.
 * @return Logical translation relative to Yoga's viewport-local origin.
 */
SkPoint ConsoleView::GetChildOffset(const Element& child) const noexcept {
    if (&child != command_row_.get()) {
        return SkPoint::Make(0, 0);
    }
    const auto top = static_cast<double>(published_count_) * published_row_height_;
    return SkPoint::Make(0, static_cast<float>(top - output_->GetScrollOffset()));
}

/**
 * @brief Forward input from the editable line and finish the gesture after the prompt moves.
 * @param event Pointer event in console-local coordinates.
 * @return True when the transcript moved or began scrolling.
 */
bool ConsoleView::OnPointer(const PointerEvent& event) {
    using Source            = PointerEvent::ScrollSource;
    const bool continuation = event.scroll_source_ == Source::FINGER_END ||
                              (event.scroll_source_ == Source::MOMENTUM &&
                               event.scroll_phase_ != PointerEvent::ScrollPhase::NONE);
    return event.type_ == PointerEvent::Type::SCROLL &&
           (continuation || command_row_->GetBounds()
                                .makeOffset(GetChildOffset(*command_row_))
                                .contains(event.x_, event.y_)) &&
           output_->OnPointer(event);
}

/**
 * @brief Retire the scroll motion forwarded to the transcript.
 */
void ConsoleView::OnScrollCancelled() noexcept {
    output_->OnScrollCancelled();
}

/**
 * @brief Apply submit and history commands received by the input.
 * @param command Enter, Up, or Down.
 * @return True to suppress ordinary text navigation for the shortcut.
 */
bool ConsoleView::HandleShortcut(TextCommand command) {
    if (command == TextCommand::ENTER) {
        static_cast<void>(SubmitCommand());
    } else if (command == TextCommand::UP && !history_.empty()) {
        if (!history_index_) {
            draft_         = GetCommandText();
            history_index_ = history_.size() - 1;
        } else if (*history_index_ != 0) {
            --*history_index_;
        }
        static_cast<void>(input_->SetText(history_[*history_index_]));
    } else if (command == TextCommand::DOWN && history_index_) {
        if (++*history_index_ == history_.size()) {
            static_cast<void>(SetCommandText(draft_));
        } else {
            static_cast<void>(input_->SetText(history_[*history_index_]));
        }
    }
    return true;
}

/**
 * @brief Coordinate font changes and update row geometry in the next frame.
 * @param name Font family or size attribute.
 * @param value Font attribute value.
 * @return True if the input text renderer accepted it.
 */
bool ConsoleView::SetConsoleFont(std::string_view name, std::string_view value) {
    if (!input_->SetAttribute(name, value)) {
        return false;
    }
    prompt_->SetAttribute(name, value);
    if (name == kFontFamilyAttribute) {
        font_family_.assign(value);
    } else {
        font_size_.assign(value);
        row_height_ = std::max(1.f, std::ceil(*Detail::ParseNumber(value) * 1.5f));
        input_->EditLayout([&](YGNodeRef node) { YGNodeStyleSetHeight(node, row_height_); });
    }
    reset_rows_ = true;
    RequestOutputUpdate();
    return true;
}

/**
 * @brief Trim storage while preserving the count displaced from the visible model.
 */
void ConsoleView::TrimOutput() {
    const auto excess = lines_.size() - std::min(lines_.size(), scrollback_limit_);
    evicted_rows_ += std::min(excess, published_count_ - evicted_rows_);
    for (std::size_t index = 0; index < excess; ++index) {
        lines_.pop_front();
    }
}

/**
 * @brief Defer output updates to the next prepared frame.
 */
void ConsoleView::RequestOutputUpdate() {
    if (!std::exchange(output_pending_, true)) {
        Invalidate();
    }
}

/**
 * @brief Resolve a row that can still be requested between an append and paint.
 * @param index Index in the published model.
 * @return Retained text, or an empty string for an evicted row.
 */
std::string_view ConsoleView::ReadPublishedLine(std::size_t index) const noexcept {
    if (index >= evicted_rows_) {
        return GetOutputLine(index - evicted_rows_).value_or(std::string_view{});
    }
    return {};
}

/**
 * @brief Update the list once per frame, following output only while at the tail.
 */
void ConsoleView::PublishOutput() {
    const auto offset = output_->GetScrollOffset();
    const auto bottom = output_->GetScrollLimit();
    const bool seek   = std::exchange(seek_tail_, false) ||
                      (follow_tail_ && offset + 1 >= bottom && !output_->IsScrollAnimating());
    const auto removed = std::exchange(evicted_rows_, 0);
    const auto count   = lines_.size();
    const bool rebuild = std::exchange(reset_rows_, false);
    const bool refresh = std::exchange(refresh_last_, false);
    output_pending_    = false;

    if (published_row_height_ != row_height_) {
        output_->SetRowHeight(row_height_);
        output_->SetEndInset(row_height_ + kVerticalInset);
    }
    const bool modelChanged = count != published_count_ || removed != 0;
    if (rebuild || (modelChanged && !output_->SetUniformItemCount(count, removed))) {
        output_->SetItems(
            count,
            [this] {
                auto row = std::make_shared<Label>();
                row->SetAttribute(kFontFamilyAttribute, font_family_);
                row->SetAttribute(kFontSizeAttribute, font_size_);
                row->SetAttribute(kWrapAttribute, kFalse);
                row->SetTextColor(output_color_);
                row->SetClipToOutline(true);
                return row;
            },
            [this](Element& row, std::size_t index) {
                SetOutputRowText(static_cast<Label&>(row), ReadPublishedLine(index));
            });
    } else if (refresh && removed == 0 && published_count_ != 0) {
        output_->RefreshItems(published_count_ - 1, 1);
    }
    if (seek) {
        output_->ScrollToIndex(count);
    } else if (rebuild || published_row_height_ != row_height_) {
        const auto anchor = offset / published_row_height_ - static_cast<double>(removed);
        output_->ScrollTo(std::max(0.0, anchor) * row_height_);
    }
    published_row_height_ = row_height_;
    published_count_      = count;
}

}
