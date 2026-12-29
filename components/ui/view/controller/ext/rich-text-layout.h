/**
 * @file rich-text-layout.h
 * @brief Keeps rich text shaped in independently laid-out groups of hard paragraphs.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_TEXT_LAYOUT_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_TEXT_LAYOUT_H

#include "rich-text-run.h"

#include "include/core/SkRect.h"

#include "common/thread/stop-token-value.h"

#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

class SkCanvas;

namespace skia::textlayout {
struct ParagraphStyle;
}

namespace XOS::UI::Detail {

class TextParagraph;

/**
 * @brief Retains rich-text shaping and uses cumulative block heights to query the viewport.
 */
class RichTextLayout final {
public:

    /**
     * @brief Create an empty shape cache.
     */
    RichTextLayout();

    /**
     * @brief Release cached paragraphs and their painting indexes.
     */
    ~RichTextLayout();

    /**
     * @brief Adopt a fully prepared set of paragraph shapes.
     * @param other Independent layout whose storage is transferred.
     * @return This layout.
     */
    RichTextLayout& operator=(RichTextLayout&& other) noexcept;

    /**
     * @brief Replace the cached shaping inputs.
     * @param text Document text with one object replacement character per image.
     * @param runs Source spans and inline images in document order.
     * @param runEnds Exclusive UTF-16 end of each run.
     * @param style Default Skia paragraph and text style.
     * @param independent True to create independent font and Unicode state on a worker.
     * @param stop Optional cancellation for an unpublished layout. Cancellation clears it.
     */
    void Build(
        std::u16string_view                     text,
        std::span<const RichTextRun>            runs,
        std::span<const std::size_t>            runEnds,
        const skia::textlayout::ParagraphStyle& style,
        bool                                    independent = false,
        Common::StopToken                       stop        = {});

    /**
     * @brief Retain whole blocks contained in the unchanged prefix and suffix of an edit.
     * @param first First changed UTF-16 unit.
     * @param oldLast Beginning of the unchanged suffix before the edit.
     * @param newLast Beginning of the unchanged suffix after the edit.
     * @param oldSuffixRun First unchanged run after the edit region in the old document.
     * @param newSuffixRun First unchanged run after the edit region in the new document.
     */
    void RetainOutsideChange(
        std::size_t first,
        std::size_t oldLast,
        std::size_t newLast,
        std::size_t oldSuffixRun,
        std::size_t newSuffixRun) noexcept;

    /**
     * @brief Discard the shape and all width-dependent geometry.
     */
    void Reset() noexcept;

    /**
     * @brief Check whether the current document is ready to wrap and paint.
     * @return True after an edit or a change of paragraph style.
     */
    [[nodiscard]] bool NeedsBuild() const noexcept;

    /**
     * @brief Wrap the retained shape at a new width.
     * @param width Logical paragraph width.
     * @param stop Optional cancellation for an unpublished layout.
     * @return Maximum occupied width and cumulative height in logical pixels.
     */
    [[nodiscard]] SkSize Layout(float width, Common::StopToken stop = {});

    /**
     * @brief Paint text, image and selection geometry intersecting the canvas clip.
     * @param canvas Borrowed canvas with the document origin and viewport clip applied.
     * @param runs Source image assets referenced by the shape.
     * @param selection Ascending half-open range of selected UTF-16 offsets.
     * @param color Selection overlay color.
     */
    void Paint(
        SkCanvas&                           canvas,
        std::span<const RichTextRun>        runs,
        std::pair<std::size_t, std::size_t> selection,
        SkColor                             color);

    /**
     * @brief Find the document insertion point on the paragraph under the pointer.
     * @param point Position relative to the document origin.
     * @return UTF-16 offset and whether to round forward to a grapheme boundary.
     */
    [[nodiscard]] std::pair<std::size_t, bool> HitIndex(SkPoint point) const;

    /**
     * @brief Pick an actual grapheme without snapping whitespace to the nearest caret.
     * @param point Position relative to the document origin.
     * @return UTF-16 offset of the grapheme, or empty off the text.
     */
    [[nodiscard]] std::optional<std::size_t> HitGlyph(SkPoint point) const noexcept;

private:

    /**
     * @brief Bounded group of hard paragraphs sharing one Skia shape.
     */
    struct Block;

    /**
     * @brief Retained blocks in source order, with monotonically increasing bottom edges.
     */
    std::vector<Block> blocks_;

    /**
     * @brief Last wrap width, including zero when supplied by the caller.
     */
    std::optional<float> width_;

    /**
     * @brief Cached document extent at the current wrap width.
     */
    SkSize size_ = SkSize::Make(0, 0);

    /**
     * @brief Whether line styles require each hard line to shape independently.
     */
    bool hard_lines_ = false;

    /**
     * @brief Whether the retained blocks need to be reconciled with the source document.
     */
    bool needs_build_ = true;
};

}

#endif
