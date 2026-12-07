/**
 * @file text-input-state.h
 * @brief Exposes the current editing context to native input methods.
 */

#ifndef NXR_UI_PLATFORM_TEXT_INPUT_STATE_H
#define NXR_UI_PLATFORM_TEXT_INPUT_STATE_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace XOS::UI {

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
     * @brief Caret rectangle height in logical pixels.
     */
    float height_ = 0;

    /**
     * @brief Half-open range in committed text replaced for the active preedit, in UTF-16 units.
     * @details An absent range uses the text selection. Private editor state omits this range.
     */
    std::optional<std::pair<std::size_t, std::size_t>> marked_replacement_ = {};
};

}

#endif
