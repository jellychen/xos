/**
 * @file utf8-surrounding-text.cc
 * @brief Maps byte-addressed input-method operations to Unicode scalar boundaries.
 */

#include "utf8-surrounding-text.h"

#include "text-input-state.h"
#include "unicode.h"

#include <algorithm>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Count the encoded bytes for a scalar starting at the given UTF-16 code unit.
 * @param unit BMP code unit or the leading surrogate of a pair.
 * @return Number of encoded UTF-8 bytes.
 */
unsigned EncodedSize(char16_t unit) noexcept {
    if (unit < 0x80) {
        return 1;
    }
    if (unit < 0x800) {
        return 2;
    }
    return unit >= 0xd800 && unit <= 0xdbff ? 4 : 3;
}

/**
 * @brief Extend a window on one side while preserving UTF-16 scalar boundaries.
 * @param text Editor contents.
 * @param offset Current scalar boundary.
 * @param budget Remaining UTF-8 bytes, decremented for each included scalar.
 * @param forward True to extend after the selection and false to extend before it.
 * @return New scalar-aligned UTF-16 boundary.
 */
std::size_t
Extend(std::u16string_view text, std::size_t offset, std::size_t& budget, bool forward) noexcept {
    while (forward ? offset != text.size() : offset != 0) {
        auto first = forward ? offset : offset - 1;
        if (!forward && first && !IsUtf16Boundary(text, first)) {
            --first;
        }
        const auto bytes = EncodedSize(text[first]);
        const auto next  = forward ? first + (bytes == 4 ? 2 : 1) : first;
        if (bytes > budget || !IsUtf16Boundary(text, next)) {
            break;
        }
        budget -= bytes;
        offset = next;
    }
    return offset;
}

/**
 * @brief Detect a UTF-8 code point boundary at a protocol offset.
 * @param text Borrowed UTF-8 text.
 * @param offset Byte offset including end of text.
 * @return True when within bounds and away from continuation bytes.
 */
bool IsUtf8Boundary(std::string_view text, std::size_t offset) noexcept {
    return offset <= text.size() &&
           (offset == text.size() || (static_cast<unsigned char>(text[offset]) & 0xc0) != 0x80);
}

}

/**
 * @brief Map the advertised surrounding deletion to an exact UTF-16 document range.
 * @param before Number of UTF-8 bytes before the selection.
 * @param after Number of UTF-8 bytes after the selection.
 * @return The selection and deletion interval when both endpoints are valid.
 */
std::optional<std::pair<std::size_t, std::size_t>> Utf8SurroundingText::GetReplacementRange(
    std::size_t before,
    std::size_t after) const {
    const auto left  = std::min(anchor_, cursor_);
    const auto right = std::max(anchor_, cursor_);
    if (before > left || after > text_.size() - right || !IsUtf8Boundary(text_, left - before) ||
        !IsUtf8Boundary(text_, right + after)) {
        return {};
    }
    const std::string_view text(text_);
    return std::pair{
        first_ - ToUtf16(text.substr(left - before, before)).size(),
        last_ + ToUtf16(text.substr(right, after)).size()};
}

/**
 * @brief Encode bounded surrounding text and keep the selection's original direction.
 * @param state UTF-16 editor snapshot.
 * @param maxBytes Maximum length of the resulting UTF-8 message.
 * @return Bounded context when the selection can be safely represented.
 */
std::optional<Utf8SurroundingText> MakeUtf8SurroundingText(
    const TextInputState& state,
    std::size_t           maxBytes) {
    return MakeUtf8SurroundingText(state.text_, state, maxBytes);
}

/**
 * @brief Encode nearby text without first copying or encoding the complete document.
 * @param text Borrowed committed UTF-16 value.
 * @param state Selection and preedit replacement metadata.
 * @param maxBytes Maximum length of the resulting UTF-8 message.
 * @return Bounded context when the selection can be safely represented.
 */
std::optional<Utf8SurroundingText> MakeUtf8SurroundingText(
    std::u16string_view   text,
    const TextInputState& state,
    std::size_t           maxBytes) {
    const auto [first, last] = state.marked_replacement_.value_or(
        std::pair{std::min(state.anchor_, state.caret_), std::max(state.anchor_, state.caret_)});
    if (!state.enabled_ || state.password_ || first > last || !IsUtf16Boundary(text, first) ||
        !IsUtf16Boundary(text, last) || (!state.marked_replacement_ && last - first > maxBytes)) {
        return {};
    }
    const auto selected =
        state.marked_replacement_ ? std::u16string_view{} : text.substr(first, last - first);
    if (!IsWellFormedUtf16(selected)) {
        return {};
    }
    auto encoded = ToUtf8(selected);
    if (encoded.size() > maxBytes) {
        return {};
    }
    const auto budget     = maxBytes - encoded.size();
    auto       leftBudget = budget / 2;
    auto       begin      = Extend(text, first, leftBudget, false);
    auto       remaining  = budget - (budget / 2 - leftBudget);
    const auto end        = Extend(text, last, remaining, true);
    begin                 = Extend(text, begin, remaining, false);
    const auto prefix     = text.substr(begin, first - begin);
    const auto suffix     = text.substr(last, end - last);
    if (!IsWellFormedUtf16(prefix) || !IsWellFormedUtf16(suffix)) {
        return {};
    }
    auto contents = ToUtf8(prefix);
    auto cursor   = contents.size();
    auto anchor   = cursor + encoded.size();
    if (state.caret_ > state.anchor_) {
        std::swap(cursor, anchor);
    }
    contents += encoded;
    contents += ToUtf8(suffix);
    if (contents.find('\0') != std::string::npos) {
        return {};
    }
    return Utf8SurroundingText{std::move(contents), cursor, anchor, first, last};
}

/**
 * @brief Convert one advertised UTF-8 scalar boundary to a UTF-16 offset.
 * @param text Borrowed UTF-8 string.
 * @param offset Index within the UTF-8 string.
 * @return UTF-16 code unit count before the boundary, if valid.
 */
std::optional<std::size_t> GetUtf16Offset(std::string_view text, std::size_t offset) {
    if (!IsUtf8Boundary(text, offset)) {
        return {};
    }
    return ToUtf16(text.substr(0, offset)).size();
}

/**
 * @brief Encode the native edit as a single replacement and preserve any untouched selection.
 * @param state Current editor snapshot with the document and selection.
 * @param surrounding Matching bounded context, if a deletion can be resolved.
 * @param before Native byte length before the selected span.
 * @param after Native byte length after the selected span.
 * @param committed Confirmed text or no insertion.
 * @return One edit for the full transaction, or no event on an empty or invalid edit.
 */
std::optional<TextInputEvent> MakeUtf8SurroundingEdit(
    const TextInputState&           state,
    const Utf8SurroundingText*      surrounding,
    std::size_t                     before,
    std::size_t                     after,
    std::optional<std::string_view> committed) {
    TextInputEvent event;
    event.type_ = TextInputEvent::Type::COMMIT;
    if (committed) {
        event.text_ = ToUtf16(*committed);
        if (!committed->empty() && event.text_.empty()) {
            return {};
        }
    }
    if (surrounding && (before || after)) {
        if (const auto range = surrounding->GetReplacementRange(before, after)) {
            event.type_              = TextInputEvent::Type::REPLACE;
            event.replacement_       = range;
            event.exact_replacement_ = true;
            if (!committed) {
                const auto selected = surrounding->last_ - surrounding->first_;
                if (selected && state.marked_replacement_) {
                    /*
                     * The advertised text omits the committed span covered by preedit.
                     */
                    if (surrounding->last_ > state.text_.size()) {
                        return {};
                    }
                    event.text_ = state.text_.substr(surrounding->first_, selected);
                } else if (selected) {
                    const auto [first, last] =
                        std::minmax(surrounding->cursor_, surrounding->anchor_);
                    event.text_ =
                        ToUtf16(std::string_view(surrounding->text_).substr(first, last - first));
                    if (event.text_.size() != selected) {
                        return {};
                    }
                }
                const auto end         = range->first + selected;
                event.selection_after_ = state.anchor_ > state.caret_
                                             ? std::pair{end, range->first}
                                             : std::pair{range->first, end};
            }
            return event;
        }
    }
    return committed ? std::optional<TextInputEvent>(std::move(event)) : std::nullopt;
}

}
