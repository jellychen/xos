/**
 * @file text-block-layout.h
 * @brief Keeps shaped paragraphs near the viewport of a large multiline editor.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_TEXT_BLOCK_LAYOUT_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_TEXT_BLOCK_LAYOUT_H

#include "text-block-preedit.h"

#include "../../../renderer/text/text-paragraph.h"
#include "../container/list-row-heights.h"

#include "modules/skparagraph/include/ParagraphStyle.h"

#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace skia::textlayout {
class ParagraphBuilder;
class TextStyle;
}

namespace XOS::UI::Detail {

/**
 * @brief UTF-16 characters that delimit the hard lines of the editor.
 */
inline constexpr std::u16string_view kTextHardBreaks = u"\r\n\u2028\u2029";

/**
 * @brief UTF-16 size at which editors virtualize paragraphs and bypass Skia's shared shape cache.
 */
inline constexpr std::size_t kLargeEditorTextLength = 32768;

/**
 * @brief Indexes blocks separated by paragraph breaks and shapes them on demand.
 */
class TextBlockLayout final {
public:

    /**
     * @brief Append one displayed block to a Skia builder, optionally with syntax styles.
     */
    using AppendText = std::function<void(
        skia::textlayout::ParagraphBuilder&,
        const std::u16string&,
        const skia::textlayout::TextStyle&,
        std::u16string_view,
        std::size_t)>;

    /**
     * @brief Return the formatter state at an indexed source offset for use in the shape key.
     */
    using GetContext = std::function<std::u16string_view(std::size_t, std::size_t, std::size_t)>;

    /**
     * @brief Apply per-line style and return the measured leading indentation.
     */
    using ConfigureParagraph = std::function<float(skia::textlayout::ParagraphStyle&, std::size_t)>;

    /**
     * @brief Create a layout whose blocks use the supplied text formatter.
     * @param append Callback owned by the layout, or empty to append unstyled text.
     * @param context Optional provider of the lexical state before each block.
     * @param configure Optional paragraph styling for hard-line partitions.
     */
    explicit TextBlockLayout(
        AppendText         append    = {},
        GetContext         context   = {},
        ConfigureParagraph configure = {});

    /**
     * @brief Invalidate cached line counts after a formatting-only change.
     * @param offset First potentially changed UTF-16 offset in the source text.
     */
    void InvalidatePresentation(std::size_t offset) noexcept;

    /**
     * @brief Borrowed shaped block and its location in the document.
     */
    struct Block {
        /**
         * @brief Layout retained until the next lookup can evict its cache entry.
         */
        TextParagraph* paragraph_ = nullptr;

        /**
         * @brief Inclusive UTF-16 start in the display document.
         */
        std::size_t first_ = 0;

        /**
         * @brief Exclusive UTF-16 end, excluding the separating line break.
         */
        std::size_t last_ = 0;

        /**
         * @brief Logical top relative to the beginning of the document.
         */
        float top_ = 0;

        /**
         * @brief Leading offset of the laid-out paragraph relative to the content viewport.
         */
        float left_ = 0;
    };

    /**
     * @brief Index an eligible text document and retain reusable shaped blocks.
     * @param text Borrowed display text, copied for cache validation on subsequent edits.
     * @param width Logical paragraph wrap width.
     * @param style Skia paragraph style shared by all blocks.
     * @param hardLines True to give each hard line independent alignment and wrapping.
     * @param chunkLongLines True to bound shaping of oversized source lines at soft boundaries.
     * @return True when the document's paragraph ranges and estimated heights were indexed.
     */
    [[nodiscard]] bool Prepare(
        std::u16string_view                     text,
        float                                   width,
        const skia::textlayout::ParagraphStyle& style,
        bool                                    hardLines      = false,
        bool                                    chunkLongLines = false);

    /**
     * @brief Report whether the current index gives each hard line its own block.
     * @return True for individual hard-line layout.
     */
    [[nodiscard]] bool UsesHardLines() const noexcept;

    /**
     * @brief Re-estimate block heights at a new width using the existing paragraph index.
     * @param width Logical paragraph wrap width.
     * @return True when the height index was installed.
     */
    [[nodiscard]] bool Reflow(float width);

    /**
     * @brief Preview an IME replacement in one indexed block without editing the document.
     * @param offset Start in the committed UTF-16 document.
     * @param erased Number of committed code units temporarily covered by the candidate.
     * @param inserted Borrowed candidate text, without a hard break.
     * @return False when the replacement crosses a paragraph boundary or changes partitioning.
     */
    [[nodiscard]] bool
    SetPreedit(std::size_t offset, std::size_t erased, std::u16string_view inserted);

    /**
     * @brief Check whether the current display uses a local overlay on committed text.
     * @return True when an IME candidate is staged separately from the indexed document.
     */
    [[nodiscard]] bool HasPreedit() const noexcept;

    /**
     * @brief Restore the committed block and its most recent height.
     */
    void ClearPreedit() noexcept;

    /**
     * @brief Update an indexed block when the replacement preserves its outer boundaries.
     * @param offset Inclusive UTF-16 start in the previous display text.
     * @param erased Number of removed UTF-16 code units.
     * @param inserted Replacement text.
     * @return True when the index and cached document were updated in place.
     */
    [[nodiscard]] bool
    UpdateSpan(std::size_t offset, std::size_t erased, std::u16string_view inserted) noexcept;

    /**
     * @brief Read the total logical height including estimates for unmeasured blocks.
     * @return Present scroll extent of the document.
     */
    [[nodiscard]] float GetHeight() const noexcept;

    /**
     * @brief Check whether the indexed block intersects the current viewport without shaping it.
     * @param position UTF-16 position in the display text.
     * @param top Inclusive viewport top in document coordinates.
     * @param bottom Exclusive viewport bottom in document coordinates.
     * @return True when the block can contribute to the displayed text or caret.
     */
    [[nodiscard]] bool IsBlockVisible(std::size_t position, float top, float bottom) const noexcept;

    /**
     * @brief Locate the shaped block containing a document position.
     * @param position UTF-16 position in display text.
     * @return Shaped block and its bounds.
     */
    [[nodiscard]] Block GetBlockAt(std::size_t position);

    /**
     * @brief Locate the shaped block intersecting a logical document offset.
     * @param y Logical vertical distance from the document origin.
     * @return Shaped block and its bounds.
     */
    [[nodiscard]] Block GetBlockAtY(float y);

    /**
     * @brief Measure blocks in the viewport and retain its current scroll anchor.
     * @param y Suggested logical scroll offset.
     * @param height Logical viewport height.
     * @return Scroll offset after resolving the visible block heights.
     */
    [[nodiscard]] float PrepareViewport(float y, float height);

    /**
     * @brief Measure only the final screenful before scrolling to the document end.
     * @param height Visible height in logical pixels.
     */
    void MeasureTail(float height);

    /**
     * @brief Visit the already measured blocks in a viewport in document order.
     * @param y Top of the viewport in document coordinates.
     * @param height Logical viewport height.
     * @param visit Function invoked with each borrowed visible block.
     */
    void Visit(float y, float height, const std::function<void(Block)>& visit);

    /**
     * @brief Resolve a wrapped visual line using the current display index.
     * @param query Whether to resolve a line number or a display UTF-16 offset.
     * @param position Zero-based value in the display document.
     * @return Visual line with its half-open range in the display document.
     */
    [[nodiscard]] std::optional<AccessibilityTextLine> GetVisualLine(
        AccessibilityTextLineQuery query,
        std::size_t                position);

private:

    /**
     * @brief Translate a block's first offset through the active display overlay.
     * @param index Valid paragraph block index.
     * @return Start of the block in the displayed text.
     */
    [[nodiscard]] std::size_t GetDisplayBlockStart(std::size_t index) const noexcept;

    /**
     * @brief Discard cached visual counts at and after the changed block.
     * @param index First block that can rewrap or inherit changed formatting.
     */
    void InvalidateVisualLinesFrom(std::size_t index) noexcept;

    /**
     * @brief Extend the exact visual line prefix by one block on explicit request.
     * @return True when another block was indexed.
     */
    bool AppendVisualLineCount();

    /**
     * @brief Find a UTF-16 position in the indexed text before applying any local preedit.
     * @param position UTF-16 position in the indexed base text.
     * @return Index of the containing block in document order.
     */
    [[nodiscard]] std::size_t FindBaseBlock(std::size_t position) const noexcept;

    /**
     * @brief Find the block containing a UTF-16 position using the paragraph index.
     * @param position UTF-16 position in the display text.
     * @return Index of the containing block in document order.
     */
    [[nodiscard]] std::size_t FindBlock(std::size_t position) const noexcept;

    /**
     * @brief Resolve the exact height and shape of an indexed block on demand.
     * @param index Current block index.
     * @param measureHeight True to publish its exact height to the scrolling layout.
     * @return Borrowed shaped block.
     */
    [[nodiscard]] Block Shape(std::size_t index, bool measureHeight = true);

    /**
     * @brief Indexed base text, or the materialized display text on the full layout path.
     */
    std::u16string text_;

    /**
     * @brief Optional IME overlay whose display offsets are independent of the base index.
     */
    std::optional<TextBlockPreedit> preedit_;

    /**
     * @brief Ordered UTF-16 ranges, with each separating line break outside both blocks.
     */
    std::vector<std::pair<std::size_t, std::size_t>> ranges_;

    /**
     * @brief Hard line count of each indexed block, in the same order as its UTF-16 range.
     */
    std::vector<std::uint8_t> line_counts_;

    /**
     * @brief Exact cumulative wrapped line counts, extended by explicit line queries.
     */
    std::vector<std::size_t> visual_line_prefix_;

    /**
     * @brief Cumulative heights initialized from per-block estimates and updated on measurement.
     */
    ListRowHeights heights_;

    /**
     * @brief Text and inherited formatting context identifying a shaped block.
     */
    using ShapeKey = std::pair<std::u16string, std::u16string>;

    /**
     * @brief Recently used blocks and their matching Skia shapes, in most-recent-first order.
     */
    std::list<std::pair<ShapeKey, TextParagraph>> shapes_;

    /**
     * @brief Block currently owning the front cache entry for unchanged text.
     */
    std::optional<std::size_t> cached_block_;

    /**
     * @brief Style applied to all current shapes.
     */
    skia::textlayout::ParagraphStyle style_;

    /**
     * @brief Current logical wrap width.
     */
    float width_ = 0;

    /**
     * @brief Optional builder hook used for visual spans without changing document coordinates.
     */
    AppendText append_;

    /**
     * @brief Optional formatter state provider, evaluated before looking up a cached block.
     */
    GetContext context_;

    /**
     * @brief Optional formatter for independently styled hard lines.
     */
    ConfigureParagraph configure_;

    /**
     * @brief Whether the current index has one block per hard line.
     */
    bool hard_lines_ = false;

    /**
     * @brief Whether long source paragraphs may have extra visual wrap boundaries.
     */
    bool chunk_long_lines_ = false;
};

}

#endif
