/**
 * @file text-input-event.h
 * @brief Defines the portable input method and keyboard event protocol.
 */

#ifndef NXR_UI_PLATFORM_TEXT_INPUT_EVENT_H
#define NXR_UI_PLATFORM_TEXT_INPUT_EVENT_H

#include <cstddef>
#include <optional>
#include <string>
#include <utility>

namespace XOS::UI {

/**
 * @brief Identifies an edit or focus command independently of the raw keyboard layout.
 */
enum class TextCommand {
    /**
     * @brief Move to the previous grapheme.
     */
    LEFT,

    /**
     * @brief Move to the next grapheme.
     */
    RIGHT,

    /**
     * @brief Move the caret to the preceding visual line.
     */
    UP,

    /**
     * @brief Move the caret to the following visual line.
     */
    DOWN,

    /**
     * @brief Move to the beginning of the current line.
     */
    HOME,

    /**
     * @brief Move to the end of the current line.
     */
    END,

    /**
     * @brief Delete the previous grapheme or selection.
     */
    BACKSPACE,

    /**
     * @brief Delete the next grapheme or selection.
     */
    DELETE_FORWARD,

    /**
     * @brief Select the entire field.
     */
    SELECT_ALL,

    /**
     * @brief Copy the selection to the native clipboard.
     */
    COPY,

    /**
     * @brief Copy the selection and then remove it from the editor.
     */
    CUT,

    /**
     * @brief Paste plain text from the native clipboard.
     */
    PASTE,

    /**
     * @brief Undo an edit.
     */
    UNDO,

    /**
     * @brief Redo an edit.
     */
    REDO,

    /**
     * @brief Submit or insert a line break.
     */
    ENTER,

    /**
     * @brief Activate the focused control.
     */
    ACTIVATE,

    /**
     * @brief Move focus forward or backward.
     */
    TAB,

    /**
     * @brief Cancel the current composition or the application-defined action.
     */
    ESCAPE,

    /**
     * @brief Move to the start of the current or preceding word.
     */
    PREVIOUS_WORD_START,

    /**
     * @brief Move to the start of the following word.
     */
    NEXT_WORD_START,

    /**
     * @brief Move to the end of the current or following word.
     */
    NEXT_WORD_END,

    /**
     * @brief Delete back to the previous word start or delete the selection.
     */
    DELETE_WORD_BACKWARD,

    /**
     * @brief Delete through the next word end or delete the selection.
     */
    DELETE_WORD_FORWARD,
};

/**
 * @brief Carries native text, preedit changes or editing commands to the focused view.
 */
struct TextInputEvent {
    /**
     * @brief Determines which payload fields are meaningful.
     */
    enum class Type {
        /**
         * @brief Replace the active selection or marked range with confirmed text.
         */
        COMMIT,

        /**
         * @brief Replace the current preedit without changing the committed document.
         */
        MARK,

        /**
         * @brief Discard the native preedit and keep committed text.
         */
        UNMARK,

        /**
         * @brief Replace a specific committed text range.
         */
        REPLACE,

        /**
         * @brief Run an editing or focus command.
         */
        COMMAND,

        /**
         * @brief Accept the editor's current preedit without sending its text back to the platform.
         */
        CONFIRM_MARKED,

        /**
         * @brief Move the selection within the current preedit without replacing its text.
         */
        MARK_SELECTION,
    };

    /**
     * @brief Edit event category.
     */
    Type type_ = Type::COMMAND;

    /**
     * @brief Confirmed or composing UTF-16 text.
     */
    std::u16string text_;

    /**
     * @brief Optional half-open UTF-16 range in committed text.
     */
    std::optional<std::pair<std::size_t, std::size_t>> replacement_;

    /**
     * @brief Native preedit selection start in UTF-16 code units.
     */
    std::size_t mark_start_ = 0;

    /**
     * @brief Native preedit selection end in UTF-16 code units.
     */
    std::size_t mark_end_ = 0;

    /**
     * @brief Editing command for a COMMAND event.
     */
    TextCommand command_ = TextCommand::ENTER;

    /**
     * @brief True to preserve the selection anchor while moving or tabbing backward.
     */
    bool extend_ = false;

    /**
     * @brief Optional anchor and caret in the document after an explicit replacement.
     */
    std::optional<std::pair<std::size_t, std::size_t>> selection_after_;

    /**
     * @brief Apply an explicit replacement at Unicode scalar boundaries.
     */
    bool exact_replacement_ = false;

    /**
     * @brief Hide the caret while displaying this preedit.
     */
    bool hide_mark_caret_ = false;
};

/**
 * @brief Build a portable edit or focus command event.
 * @param command Native command after translation.
 * @param extend True when shift modifies the command.
 * @return Command event without a text payload.
 */
[[nodiscard]] inline TextInputEvent MakeTextCommand(TextCommand command, bool extend = false) {
    TextInputEvent event;
    event.command_ = command;
    event.extend_  = extend;
    return event;
}

}

#endif
