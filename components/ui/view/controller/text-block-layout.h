/**
 * @file text-block-layout.h
 * @brief Keeps shaped paragraphs near the viewport of a large multiline editor.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_TEXT_BLOCK_LAYOUT_H
#define NXR_UI_VIEW_CONTROLLER_TEXT_BLOCK_LAYOUT_H

#include "text-block-preedit.h"

#include "../../renderer/text/text-paragraph.h"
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
        std::u16string_view)>;

    /**
     * @brief Return the formatter state at an indexed source offset for use in the shape key.
     */
    using GetContext = std::function<std::u16string_view(std::size_t)>;

    /**
     * @brief Create a layout whose blocks use the supplied text formatter.
     * @param append Callback owned by the layout, or empty to append unstyled text.
     * @param context Optional provider of the lexical state before each block.
     */
    explicit TextBlockLayout(AppendText append = {}, GetContext context = {});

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
    };

    /**
     * @brief Index an eligible text document and retain reusable shaped blocks.
     * @param text Borrowed display text, copied for cache validation on subsequent edits.
     * @param width Logical paragraph wrap width.
     * @param style Skia paragraph style shared by all blocks.
     * @return True when the document contains multiple independently shaped blocks.
     */
    [[nodiscard]] bool
    Prepare(std::u16string_view text, float width, const skia::textlayout::ParagraphStyle& style);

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
     * @return False when the replacement must be laid out by the full document path.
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
     * @brief Update an indexed block when an edit leaves its line breaks intact.
     * @param offset Inclusive UTF-16 start in the previous display text.
     * @param erased Number of removed UTF-16 code units.
     * @param inserted Replacement text.
     */
    void UpdateSpan(std::size_t offset, std::size_t erased, std::u16string_view inserted) noexcept;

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

private:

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
     * @return Borrowed shaped block.
     */
    [[nodiscard]] Block Shape(std::size_t index);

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
};

}

#endif
