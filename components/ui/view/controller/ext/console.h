/**
 * @file console.h
 * @brief Declares a reusable console for application command input and diagnostic output.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_CONSOLE_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_CONSOLE_H

#include "../../base/element-group.h"

#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace XOS::UI {

class Label;
class ListView;

namespace Detail {
class ConsoleInput;
}

/**
 * @brief A virtualized terminal transcript ending in a persistent native editor.
 * @details Create on the UI thread and post worker output to that thread before appending.
 *          Commands are sent to the application's event listeners and command handler.
 */
class ConsoleView final : public ElementGroup {
public:

    /**
     * @brief Handles a submitted UTF-8 command, borrowed for the duration of the callback.
     */
    using CommandHandler = std::function<void(std::string_view)>;

    /**
     * @brief Create the scrollback, prompt, and editable command line.
     */
    ConsoleView();

    /**
     * @brief Disconnect internal callbacks before releasing the console.
     */
    ~ConsoleView() override;

    /**
     * @brief Apply appearance, scrollback, history or inherited element attributes.
     * @param name Attribute name.
     * @param value Attribute value.
     * @return True when the value is valid for the named attribute.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Append diagnostic text and assemble lines across calls.
     * @param text UTF-8 output which may contain LF, CRLF, or an incomplete line.
     * @details A bare CR replaces the current line when the next text arrives.
     */
    void AppendOutput(std::string_view text);

    /**
     * @brief Write text followed by a line feed.
     * @param text UTF-8 output to write.
     */
    void AppendLine(std::string_view text);

    /**
     * @brief Remove all diagnostic output and discard any partial line.
     */
    void ClearOutput();

    /**
     * @brief Set the number of most recent lines retained in scrollback.
     * @param count Positive limit, up to INT32_MAX.
     * @return True when the limit is valid.
     */
    bool SetScrollbackLimit(std::size_t count);

    /**
     * @brief Count currently retained output lines, including an open line.
     * @return Number of available lines.
     */
    [[nodiscard]] std::size_t GetOutputLineCount() const noexcept;

    /**
     * @brief Read a retained output line.
     * @param index Zero-based index from the oldest retained line.
     * @return Borrowed UTF-8 until the next output mutation, or empty optional if out of range.
     */
    [[nodiscard]] std::optional<std::string_view> GetOutputLine(std::size_t index) const noexcept;

    /**
     * @brief Control automatic scrolling when the viewport is already at the bottom.
     * @param enabled True to follow new output and immediately return to the latest line.
     */
    void SetFollowTail(bool enabled);

    /**
     * @brief Scroll to the newest output on the next frame.
     */
    void ScrollToBottom();

    /**
     * @brief Replace the prompt shown and echoed before each command.
     * @param prompt UTF-8 prompt prefix.
     */
    void SetPrompt(std::string_view prompt);

    /**
     * @brief Replace the text being edited and place the caret at its end.
     * @param text Single-line UTF-8 command.
     * @return True if the value was accepted.
     */
    bool SetCommandText(std::string_view text);

    /**
     * @brief Read the command line's committed text.
     * @return Owned UTF-8 text.
     */
    [[nodiscard]] std::string GetCommandText() const;

    /**
     * @brief Change how many commands Up and Down can recall.
     * @param count Number of entries to keep, or zero to disable recording.
     */
    void SetHistoryLimit(std::size_t count);

    /**
     * @brief Forget the command history while keeping the current input.
     */
    void ClearHistory();

    /**
     * @brief Set the callback invoked after an uncanceled command event.
     * @param handler Application handler, or empty to disconnect it.
     */
    void SetOnCommand(CommandHandler handler);

    /**
     * @brief Echo, record, and deliver the committed command.
     * @return True if a nonblank command was submitted.
     */
    bool SubmitCommand();

protected:

    /**
     * @brief Route focus requests to the text editor.
     * @return Internal command field.
     */
    [[nodiscard]] Element* GetProgrammaticFocusTarget() noexcept override;

    /**
     * @brief Publish new output once before the native frame is painted.
     * @param timestamp Native frame time.
     * @return False because output does not require continuous frames.
     */
    bool OnFrame(Window::Clock::time_point timestamp) override;

    /**
     * @brief Position the editor at the trailing edge of the scrolled transcript.
     * @param child Direct child being drawn or hit tested.
     * @return Scroll-relative translation for the prompt row.
     */
    [[nodiscard]] SkPoint GetChildOffset(const Element& child) const noexcept override;

    /**
     * @brief Forward wheel input over the prompt to the transcript.
     * @param event Console-local pointer action.
     * @return True when the transcript consumed the action.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Discard the transcript motion started over the prompt.
     */
    void OnScrollCancelled() noexcept override;

private:

    /**
     * @brief Run an input shortcut and keep the recalled command at the caret.
     * @param command Enter, Up, or Down.
     * @return True when the shortcut was consumed.
     */
    bool HandleShortcut(TextCommand command);

    /**
     * @brief Set the visible monospace font across output, prompt, and editor.
     * @param name Font attribute name.
     * @param value Value accepted by the editor.
     * @return True on success.
     */
    bool SetConsoleFont(std::string_view name, std::string_view value);

    /**
     * @brief Drop oldest lines and record the viewport anchor displacement.
     */
    void TrimOutput();

    /**
     * @brief Schedule a single frame for any number of pending writes.
     */
    void RequestOutputUpdate();

    /**
     * @brief Map a published logical index to the current scrollback.
     * @param index Index relative to the last published model.
     * @return The retained line, or empty text if the row was evicted.
     */
    [[nodiscard]] std::string_view ReadPublishedLine(std::size_t index) const noexcept;

    /**
     * @brief Reconcile logical rows and restore the reader's scroll position.
     */
    void PublishOutput();

    /**
     * @brief Internal recycled output rows and scrollbar.
     */
    std::shared_ptr<ListView> output_;

    /**
     * @brief Single persistent row containing the aligned prompt and command editor.
     */
    std::shared_ptr<ElementGroup> command_row_;

    /**
     * @brief Prompt label to the left of the command editor.
     */
    std::shared_ptr<Label> prompt_;

    /**
     * @brief Native editable command entry.
     */
    std::shared_ptr<Detail::ConsoleInput> input_;

    /**
     * @brief Retained diagnostic lines, ordered from oldest to newest.
     */
    std::deque<std::string> lines_;

    /**
     * @brief Retained submitted commands, ordered from oldest to newest.
     */
    std::deque<std::string> history_;

    /**
     * @brief Index of the recalled command, or empty while editing a draft.
     */
    std::optional<std::size_t> history_index_;

    /**
     * @brief Unsubmitted text saved before entering history navigation.
     */
    std::string draft_;

    /**
     * @brief Application command callback retained across event reentrancy.
     */
    std::shared_ptr<CommandHandler> on_command_;

    /**
     * @brief Font family applied to realized output rows.
     */
    std::string font_family_;

    /**
     * @brief Height of each row in logical pixels.
     */
    float row_height_ = 20;

    /**
     * @brief Font size attribute applied to realized output rows.
     */
    std::string font_size_ = "13";

    /**
     * @brief Logical height used for the last published viewport.
     */
    float published_row_height_ = row_height_;

    /**
     * @brief Foreground color of diagnostic output.
     */
    SkColor output_color_ = SkColorSetRGB(217, 223, 230);

    /**
     * @brief Maximum number of output lines retained.
     */
    std::size_t scrollback_limit_ = 10000;

    /**
     * @brief Maximum number of submitted commands retained.
     */
    std::size_t history_limit_ = 100;

    /**
     * @brief Number of rows in the last published model.
     */
    std::size_t published_count_ = 0;

    /**
     * @brief Rows of the last model dropped from the front of scrollback.
     */
    std::size_t evicted_rows_ = 0;

    /**
     * @brief True if the final line can accept more text.
     */
    bool line_open_ = false;

    /**
     * @brief True if the last chunk ended with a carriage return.
     */
    bool pending_return_ = false;

    /**
     * @brief True while an output update is waiting for the next visible frame.
     */
    bool output_pending_ = false;

    /**
     * @brief True when the last published row was extended in place.
     */
    bool refresh_last_ = false;

    /**
     * @brief True when row identities or their appearance must be recreated.
     */
    bool reset_rows_ = false;

    /**
     * @brief True when new output should follow the bottom if already there.
     */
    bool follow_tail_ = true;

    /**
     * @brief True when an explicit request must seek to the latest row.
     */
    bool seek_tail_ = false;
};

}

#endif
