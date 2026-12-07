/**
 * @file text-input-state.h
 * @brief Exposes the current editing context to native input methods.
 */

#ifndef NXR_UI_PLATFORM_TEXT_INPUT_STATE_H
#define NXR_UI_PLATFORM_TEXT_INPUT_STATE_H

#include "utf8-surrounding-text.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace XOS::UI {

/**
 * @brief Data requested by a native input method in addition to selection and session metadata.
 */
enum class TextInputQuery {
    /**
     * @brief Editor identity, text lengths and selection offsets.
     */
    SUMMARY,

    /**
     * @brief Metadata and owned committed and marked text.
     */
    TEXT,

    /**
     * @brief Metadata and the resolved candidate-window anchor.
     */
    CARET,

    /**
     * @brief Metadata, candidate geometry and a bounded UTF-8 context for byte-addressed IMEs.
     */
    SURROUNDING,

    /**
     * @brief The full editing context, including text and the candidate anchor.
     */
    FULL,

    /**
     * @brief Metadata and candidate geometry for a visible or newly revealed caret.
     */
    VISIBLE_CARET,

    /**
     * @brief Visible candidate geometry and bounded UTF-8 context for passive IME updates.
     */
    VISIBLE_SURROUNDING,
};

/**
 * @brief Snapshot of the focused text input and its candidate-window anchor.
 */
struct TextInputState {
    /**
     * @brief True when a text editor has focus.
     */
    bool enabled_ = false;

    /**
     * @brief True for a field which accepts line breaks.
     */
    bool multiline_ = false;

    /**
     * @brief True to request a number-oriented input purpose.
     */
    bool numeric_ = false;

    /**
     * @brief True for a private field whose surrounding text is withheld.
     */
    bool password_ = false;

    /**
     * @brief Editor revision incremented when text, selection or composition changes.
     */
    std::uint64_t revision_ = 0;

    /**
     * @brief Identity of the current focus session within the window client.
     */
    std::uint64_t focus_session_ = 0;

    /**
     * @brief Committed surrounding text outside password mode.
     */
    std::u16string text_;

    /**
     * @brief Active preedit outside password mode.
     */
    std::u16string marked_;

    /**
     * @brief Selection start within the preedit in UTF-16 code units.
     */
    std::size_t marked_start_ = 0;

    /**
     * @brief Selection end within the preedit in UTF-16 code units.
     */
    std::size_t marked_end_ = 0;

    /**
     * @brief Selection anchor measured in UTF-16 code units.
     */
    std::size_t anchor_ = 0;

    /**
     * @brief Selection endpoint measured in UTF-16 code units.
     */
    std::size_t caret_ = 0;

    /**
     * @brief Caret rectangle left in logical client pixels.
     */
    float x_ = 0;

    /**
     * @brief Caret rectangle top in logical client pixels.
     */
    float y_ = 0;

    /**
     * @brief Caret height in logical pixels, zero when no candidate rectangle is available.
     */
    float height_ = 0;

    /**
     * @brief Half-open range in committed text replaced for the active preedit, in UTF-16 units.
     * @details An absent range uses the text selection. Private editor state omits this range.
     */
    std::optional<std::pair<std::size_t, std::size_t>> marked_replacement_ = {};

    /**
     * @brief Length of the committed text when the payload was not requested.
     */
    std::size_t text_length_ = 0;

    /**
     * @brief Length of the active preedit when the payload was not requested.
     */
    std::size_t marked_length_ = 0;

    /**
     * @brief Committed text generation for validating a bounded context; absent on legacy
     * providers.
     */
    std::optional<std::uint64_t> document_revision_;

    /**
     * @brief Bounded UTF-8 context returned for byte-addressed input queries.
     */
    std::optional<Detail::Utf8SurroundingText> surrounding_;

    /**
     * @brief Read the committed length from either a full or a metadata snapshot.
     * @return UTF-16 length, or zero when the value is private.
     */
    [[nodiscard]] std::size_t GetTextLength() const noexcept {
        return text_.empty() ? text_length_ : text_.size();
    }

    /**
     * @brief Read the preedit length from either a full or a metadata snapshot.
     * @return UTF-16 length, or zero for an absent or private preedit.
     */
    [[nodiscard]] std::size_t GetMarkedLength() const noexcept {
        return marked_.empty() ? marked_length_ : marked_.size();
    }
};

}

#endif
