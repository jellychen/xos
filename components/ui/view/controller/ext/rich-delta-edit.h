/**
 * @file rich-delta-edit.h
 * @brief Plans a bounded, undoable replacement from a relative Delta.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_DELTA_EDIT_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_DELTA_EDIT_H

#include "rich-delta.h"

#include <optional>

namespace XOS::UI::Detail {

/**
 * @brief Minimal contiguous text and style splice affected by a change Delta.
 */
struct RichDeltaEdit {
    /**
     * @brief First changed offset in the committed UTF-16 document.
     */
    std::size_t first_ = 0;

    /**
     * @brief Count of committed units covered by the edit.
     */
    std::size_t erased_ = 0;

    /**
     * @brief Inserted text and any retained text between separate changes.
     */
    std::u16string text_;

    /**
     * @brief Replacement styles in absolute post-edit offsets.
     */
    std::vector<RichDeltaSpan> spans_;
};

/**
 * @brief Plan changes without copying the unchanged document prefix or suffix.
 * @param json Insert, delete and retain operations in source order.
 * @param text Borrowed committed text.
 * @param styles Existing spans in text order.
 * @return Validated edit, empty when an operation is malformed or splits a UTF-16 scalar.
 */
[[nodiscard]] std::optional<RichDeltaEdit> PlanRichDelta(
    std::string_view               json,
    std::u16string_view            text,
    std::span<const RichDeltaSpan> styles);

/**
 * @brief Copy only the styles that intersect the requested committed interval.
 * @param styles Existing spans in text order.
 * @param first Inclusive start of the requested range.
 * @param last Exclusive end of the requested range.
 * @return Spans clipped to the range and rebased to zero.
 */
[[nodiscard]] std::vector<RichDeltaSpan>
SliceRichStyles(std::span<const RichDeltaSpan> styles, std::size_t first, std::size_t last);

}

#endif
