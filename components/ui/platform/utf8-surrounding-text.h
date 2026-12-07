/**
 * @file utf8-surrounding-text.h
 * @brief Describes a bounded Unicode editor snapshot for byte-addressed input methods.
 */

#ifndef NXR_UI_PLATFORM_UTF8_SURROUNDING_TEXT_H
#define NXR_UI_PLATFORM_UTF8_SURROUNDING_TEXT_H

#include "text-input-event.h"

#include <string_view>

namespace XOS::UI {
struct TextInputState;
}

namespace XOS::UI::Detail {

/**
 * @brief UTF-8 byte limit accepted by Wayland text-input-v3.
 */
inline constexpr std::size_t kNativeSurroundingLimit = 4000;

/**
 * @brief Maps the advertised UTF-8 text and selection back to the UTF-16 document.
 */
struct Utf8SurroundingText {
    /**
     * @brief UTF-8 text sent to the input method, with the preedit omitted.
     */
    std::string text_;

    /**
     * @brief Byte offset of the moving selection endpoint in the advertised text.
     */
    std::size_t cursor_ = 0;

    /**
     * @brief Byte offset of the selection anchor in the advertised text.
     */
    std::size_t anchor_ = 0;

    /**
     * @brief First UTF-16 document offset of the selection or preedit replacement.
     */
    std::size_t first_ = 0;

    /**
     * @brief Last UTF-16 document offset of the selection or preedit replacement.
     */
    std::size_t last_ = 0;

    /**
     * @brief Compare both advertised text and its mapping to document offsets.
     * @param other Snapshot to compare.
     * @return True when the two snapshots describe the same input context.
     */
    bool operator==(const Utf8SurroundingText& other) const = default;

    /**
     * @brief Resolve a native deletion around the advertised selection into a document range.
     * @param before UTF-8 bytes to erase before the selection.
     * @param after UTF-8 bytes to erase after the selection.
     * @return The union of the selection and both deletions, or no value on an invalid boundary.
     */
    [[nodiscard]] std::optional<std::pair<std::size_t, std::size_t>> GetReplacementRange(
        std::size_t before,
        std::size_t after) const;
};

/**
 * @brief Encode a scalar-aligned window around the complete selection or preedit position.
 * @param state Editor snapshot in UTF-16.
 * @param maxBytes Maximum number of UTF-8 bytes available in the native protocol.
 * @return Surrounding text, or no value when private, invalid or too large to include the
 * selection.
 */
[[nodiscard]] std::optional<Utf8SurroundingText> MakeUtf8SurroundingText(
    const TextInputState& state,
    std::size_t           maxBytes);

/**
 * @brief Encode the bounded surrounding text directly from a borrowed editor value.
 * @param text Committed UTF-16 document valid for the duration of this call.
 * @param state Selection, editor mode and preedit replacement metadata.
 * @param maxBytes Maximum UTF-8 bytes accepted by the native protocol.
 * @return Scalar-aligned surrounding context, or no value when it cannot be advertised.
 */
[[nodiscard]] std::optional<Utf8SurroundingText> MakeUtf8SurroundingText(
    std::u16string_view   text,
    const TextInputState& state,
    std::size_t           maxBytes);

/**
 * @brief Decode a native byte offset in a UTF-8 input-method string.
 * @param text Borrowed native UTF-8 text.
 * @param offset Scalar boundary in UTF-8 bytes.
 * @return The corresponding UTF-16 offset, or no value for an invalid boundary.
 */
[[nodiscard]] std::optional<std::size_t> GetUtf16Offset(std::string_view text, std::size_t offset);

/**
 * @brief Combine one native deletion and commit into a single editor operation.
 * @param state Current UTF-16 editor snapshot.
 * @param surrounding Matching byte context previously sent to the input method, if available.
 * @param before UTF-8 bytes to remove before the selected span.
 * @param after UTF-8 bytes to remove after the selected span.
 * @param committed Confirmed UTF-8 text, absent for a deletion-only update.
 * @return An atomic editor operation or no event when there is no applicable change.
 */
[[nodiscard]] std::optional<TextInputEvent> MakeUtf8SurroundingEdit(
    const TextInputState&           state,
    const Utf8SurroundingText*      surrounding,
    std::size_t                     before,
    std::size_t                     after,
    std::optional<std::string_view> committed);

}

#endif
