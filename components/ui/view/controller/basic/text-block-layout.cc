/**
 * @file text-block-layout.cc
 * @brief Shapes and paints bounded portions of a large multiline document.
 */

#include "text-block-layout.h"

#include "../../../renderer/text/text-layout.h"

#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skunicode/include/SkUnicode.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <new>
#include <ranges>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Approximate number of hard lines to shape in a single block.
 */
constexpr std::size_t kBlockLines = 16;

/**
 * @brief Allow local hard-line edits to grow a block before repartitioning the document.
 */
constexpr std::size_t kEditedBlockLines = 2 * kBlockLines;

/**
 * @brief Start another block at the next hard break after this many code units.
 */
constexpr std::size_t kBlockTarget = 768;

/**
 * @brief Keep a logical paragraph above this size in its own block.
 */
constexpr std::size_t kIsolatedParagraphLength = 4096;

/**
 * @brief Breaks that also reset the shaping context of a bidirectional paragraph.
 */
constexpr std::u16string_view kParagraphBreaks = u"\r\n\u2029";

/**
 * @brief Maximum number of recent shaped blocks retained per editor.
 */
constexpr std::size_t kShapeLimit = 32;

/**
 * @brief Allow a visible oversized shape and a second oversized shape for caret or scroll queries.
 */
constexpr std::size_t kLargeShapeLimit = 2;

/**
 * @brief Budget for retaining more than one oversized shape, in UTF-16 code units.
 */
constexpr std::size_t kLargeShapeBudget = 1024 * 1024;

/**
 * @brief Estimate block extent before Skia measures its wrapped lines.
 * @param length UTF-16 length of the block.
 * @param hardLines Minimum line count from explicit breaks.
 * @param lineHeight Estimated line height in logical pixels.
 * @param unitsPerLine Estimated UTF-16 capacity of one wrapped line.
 * @return Estimated logical height used by the scroll index.
 */
float EstimateBlockHeight(
    std::size_t length,
    std::size_t hardLines,
    float       lineHeight,
    double      unitsPerLine) noexcept {
    const auto wrapped = std::ceil(static_cast<double>(length) / unitsPerLine);
    return static_cast<float>(std::max(wrapped, static_cast<double>(hardLines)) * lineHeight);
}

/**
 * @brief Count independently shaped paragraphs in an edited block.
 * @param text Block text, excluding its separator from the next block.
 * @return Paragraph count with CRLF interpreted as a single separator.
 */
std::size_t CountParagraphs(std::u16string_view text) noexcept {
    std::size_t count    = 1;
    char16_t    previous = 0;
    for (const auto unit : text) {
        if (unit == u'\r' || unit == u'\u2029' || (unit == u'\n' && previous != u'\r')) {
            ++count;
        }
        previous = unit;
    }
    return count;
}

}

/**
 * @brief Install the builder for each independently shaped block.
 * @param append Optional formatter retained for the lifetime of the layout.
 * @param context Optional formatter-state provider retained for the lifetime of the layout.
 * @param configure Optional per-hard-line paragraph formatter.
 */
TextBlockLayout::TextBlockLayout(
    AppendText         append,
    GetContext         context,
    ConfigureParagraph configure)
    : append_(std::move(append)), context_(std::move(context)), configure_(std::move(configure)) {
}

/**
 * @brief Reindex existing line breaks, retaining heights outside the edited text.
 * @param text Borrowed display text.
 * @param width Logical wrap width.
 * @param style Skia paragraph style for all blocks.
 * @param hardLines True when every hard line has separate paragraph formatting.
 * @param chunkLongLines True to lay out long source lines as bounded grapheme ranges.
 * @return True when the document's paragraph ranges and estimated heights were indexed.
 */
bool TextBlockLayout::Prepare(
    std::u16string_view                     text,
    float                                   width,
    const skia::textlayout::ParagraphStyle& style,
    bool                                    hardLines,
    bool                                    chunkLongLines) {
    ClearPreedit();
    const bool sameStyle =
        style_ == style && hard_lines_ == hardLines && chunk_long_lines_ == chunkLongLines;
    const bool sameLayout = sameStyle && width_ == width;
    if (sameStyle && !ranges_.empty() && text_ == text) {
        return Reflow(width);
    }
    decltype(ranges_)      ranges;
    decltype(line_counts_) lineCounts;
    std::vector<float>     estimates;
    const auto             fontSize     = style.getTextStyle().getFontSize();
    const auto             lineHeight   = std::max(1.f, fontSize * 1.25f);
    const auto             unitsPerLine = std::max(1.f, width) / (fontSize * .8);
    std::size_t            first        = 0;
    std::size_t            previousEnd  = 0;
    std::size_t            count        = 0;
    const auto             append       = [&](std::size_t last) {
        ranges.emplace_back(first, last);
        lineCounts.push_back(static_cast<std::uint8_t>(count));
        estimates.push_back(EstimateBlockHeight(last - first, count, lineHeight, unitsPerLine));
        count = 0;
    };
    for (std::size_t line = 0;;) {
        const auto separator = text.find_first_of(kParagraphBreaks, line);
        const auto end       = std::min(separator, text.size());

        /*
         * Rich and regular text retain the whole bidi paragraph by default.
         */
        if (end - line > kIsolatedParagraphLength && count != 0) {
            append(previousEnd);
            first = line;
        }
        if (chunkLongLines && end - line > kIsolatedParagraphLength) {
            const auto unicode = GetTextUnicode();
            auto       breaks =
                unicode ? unicode->makeBreakIterator(SkUnicode::BreakType::kGraphemes) : nullptr;
            if (breaks && breaks->setText(text.data() + line, static_cast<int>(end - line))) {
                constexpr std::size_t kChunkLength = 1536;
                auto                  preferred    = first;
                for (auto position = breaks->first(); !breaks->isDone();
                     position      = breaks->next()) {
                    const auto boundary = line + static_cast<std::size_t>(position);
                    if (boundary == end) {
                        break;
                    }
                    if (boundary > first && text[boundary - 1] == u' ') {
                        preferred = boundary;
                    }
                    if (boundary - first >= kChunkLength) {
                        /*
                         * Keep source offsets contiguous, including the space before a soft wrap.
                         */
                        const auto split =
                            preferred > first + kChunkLength - 96 ? preferred : boundary;
                        count = 1;
                        append(split);
                        first     = split;
                        preferred = split;
                    }
                }
            }
        }
        ++count;
        if (hardLines || separator == std::u16string_view::npos || count == kBlockLines ||
            end - first >= kBlockTarget) {
            append(end);
        }
        if (separator == std::u16string_view::npos) {
            break;
        }
        line = end + 1;
        if (text[end] == u'\r' && line < text.size() && text[line] == u'\n') {
            ++line;
        }
        if (count == 0) {
            first = line;
        }
        previousEnd = end;
    }
    if (!sameStyle) {
        shapes_.clear();
        cached_block_.reset();
    }
    if (sameLayout && !ranges_.empty()) {
        const auto prefix =
            static_cast<std::size_t>(std::ranges::mismatch(text_, text).in2 - text.begin());
        const auto suffix = static_cast<std::size_t>(
            std::mismatch(
                text_.rbegin(), text_.rend() - prefix, text.rbegin(), text.rend() - prefix)
                .first -
            text_.rbegin());
        std::size_t left = 0;
        while (left < ranges.size() && left < ranges_.size() && ranges[left] == ranges_[left] &&
               ranges[left].second <= prefix) {
            estimates[left] = heights_.GetHeight(left);
            ++left;
        }
        for (std::size_t oldEnd = ranges_.size(), end = ranges.size();
             oldEnd > left && end > left;) {
            const auto [oldFirst, oldLast] = ranges_[--oldEnd];
            const auto [newFirst, newLast] = ranges[--end];
            if (text_.size() - oldFirst > suffix ||
                text_.size() - oldFirst != text.size() - newFirst ||
                text_.size() - oldLast != text.size() - newLast) {
                break;
            }
            estimates[end] = heights_.GetHeight(oldEnd);
        }
    }

    ListRowHeights next(std::numeric_limits<float>::max());
    if (!next.Assign(estimates)) {
        return false;
    }
    text_.assign(text);
    cached_block_.reset();
    visual_line_prefix_.clear();
    ranges_           = std::move(ranges);
    line_counts_      = std::move(lineCounts);
    heights_          = std::move(next);
    width_            = width;
    style_            = style;
    hard_lines_       = hardLines;
    chunk_long_lines_ = chunkLongLines;
    return true;
}

/**
 * @brief Read the document's current hard-line partition rule.
 * @return True when every line is isolated.
 */
bool TextBlockLayout::UsesHardLines() const noexcept {
    return hard_lines_;
}

/**
 * @brief Rebuild only the width-dependent geometry for already indexed text.
 * @param width Logical paragraph wrap width.
 * @return True when the estimated extent is ready for lazy measurement.
 */
bool TextBlockLayout::Reflow(float width) {
    if (width == width_) {
        return true;
    }
    const auto         fontSize     = style_.getTextStyle().getFontSize();
    const auto         lineHeight   = std::max(1.f, fontSize * 1.25f);
    const auto         unitsPerLine = std::max(1.f, width) / (fontSize * .8);
    std::vector<float> estimates;
    estimates.reserve(ranges_.size());
    for (std::size_t index = 0; index < ranges_.size(); ++index) {
        const auto [first, last] = ranges_[index];
        estimates.push_back(
            EstimateBlockHeight(last - first, line_counts_[index], lineHeight, unitsPerLine));
    }
    float committedHeight = 0;
    if (preedit_) {
        auto& height    = estimates[preedit_->index_];
        committedHeight = height;
        height          = EstimateBlockHeight(
            preedit_->text_.size(), line_counts_[preedit_->index_], lineHeight, unitsPerLine);
    }
    if (!heights_.Assign(estimates)) {
        return false;
    }
    if (preedit_) {
        preedit_->committed_height_ = committedHeight;
    }
    visual_line_prefix_.clear();
    width_ = width;
    return true;
}

/**
 * @brief Build a candidate block while retaining the original document and block boundaries.
 * @param offset Inclusive UTF-16 start in the indexed base document.
 * @param erased Number of committed code units covered by the candidate.
 * @param inserted Borrowed candidate text.
 * @return True when one indexed block can represent the replacement.
 */
bool TextBlockLayout::SetPreedit(
    std::size_t         offset,
    std::size_t         erased,
    std::u16string_view inserted) {
    if (ranges_.empty() || offset > text_.size() || erased > text_.size() - offset ||
        inserted.size() > kIsolatedParagraphLength ||
        inserted.find_first_of(kTextHardBreaks) != std::u16string_view::npos) {
        return false;
    }
    const auto index         = FindBaseBlock(offset);
    const auto [first, last] = ranges_[index];
    const auto length        = last - first;
    if (offset + erased > last ||
        (length <= kIsolatedParagraphLength &&
         length - erased + inserted.size() > kIsolatedParagraphLength) ||
        std::u16string_view(text_).substr(offset, erased).find_first_of(kTextHardBreaks) !=
            std::u16string_view::npos) {
        return false;
    }

    /*
     * Allocate the entire new block before replacing the previous overlay.
     */
    auto replacement = text_.substr(first, last - first);
    replacement.replace(offset - first, erased, inserted);
    if (preedit_ && preedit_->index_ != index) {
        ClearPreedit();
    }
    const auto base = preedit_ ? preedit_->committed_height_ : heights_.GetHeight(index);
    preedit_        = TextBlockPreedit{index, std::move(replacement), base};
    InvalidateVisualLinesFrom(index);
    return true;
}

/**
 * @brief Identify whether the display text is composed over a committed paragraph index.
 * @return True when a local candidate is active.
 */
bool TextBlockLayout::HasPreedit() const noexcept {
    return preedit_.has_value();
}

/**
 * @brief Restore the original row height and release the candidate's display text.
 */
void TextBlockLayout::ClearPreedit() noexcept {
    if (preedit_) {
        InvalidateVisualLinesFrom(preedit_->index_);
        static_cast<void>(
            heights_.SetRange(preedit_->index_, std::span(&preedit_->committed_height_, 1)));
        preedit_.reset();
    }
}

/**
 * @brief Preserve unchanged blocks and their measured extents after a local replacement.
 * @param offset Inclusive UTF-16 start in the previous display text.
 * @param erased Number of removed UTF-16 code units.
 * @param inserted Replacement text.
 * @return True when the editor can retain the existing partition.
 */
bool TextBlockLayout::UpdateSpan(
    std::size_t         offset,
    std::size_t         erased,
    std::u16string_view inserted) noexcept {
    ClearPreedit();
    if (ranges_.empty() || offset > text_.size() || erased > text_.size() - offset ||
        inserted.size() > kIsolatedParagraphLength) {
        return false;
    }
    const auto next = std::ranges::upper_bound(
        ranges_, offset, {}, [](const auto& range) { return range.first; });
    const auto     current     = std::prev(next);
    const auto     length      = current->second - current->first;
    constexpr auto kBlockLimit = kBlockTarget + kIsolatedParagraphLength;
    const auto     endOfEdit   = offset + erased;
    if (endOfEdit > current->second ||
        (length <= kBlockLimit && length - erased + inserted.size() > kBlockLimit)) {
        return false;
    }

    const auto index             = static_cast<std::size_t>(current - ranges_.begin());
    auto       lines             = static_cast<std::size_t>(line_counts_[index]);
    const bool joinsOrSplitsCrLf = offset > 0 && endOfEdit < text_.size() &&
                                   text_[offset - 1] == u'\r' && text_[endOfEdit] == u'\n';
    const bool changesBreaks =
        joinsOrSplitsCrLf ||
        inserted.find_first_of(kParagraphBreaks) != std::u16string_view::npos ||
        std::u16string_view(text_).substr(offset, erased).find_first_of(kParagraphBreaks) !=
            std::u16string_view::npos;

    /*
     * Keep the old index intact on allocation failure. Prepare can rebuild from the editor value.
     */
    try {
        if (changesBreaks) {
            if (hard_lines_) {
                return false;
            }

            /*
             * Edits touching a partition boundary can join its CRLF separator across blocks.
             */
            if (offset == current->first || endOfEdit == current->second ||
                length - erased + inserted.size() > kBlockLimit) {
                return false;
            }
            auto block = text_.substr(current->first, length);
            block.replace(offset - current->first, erased, inserted);
            lines = CountParagraphs(block);
            if (lines > kEditedBlockLines) {
                return false;
            }
        }
        text_.replace(offset, erased, inserted);
    } catch (const std::bad_alloc&) {
        return false;
    }
    InvalidateVisualLinesFrom(index);
    line_counts_[index] = static_cast<std::uint8_t>(lines);
    current->second     = current->second - erased + inserted.size();
    if (erased != inserted.size()) {
        for (auto range = next; range != ranges_.end(); ++range) {
            range->first  = range->first - erased + inserted.size();
            range->second = range->second - erased + inserted.size();
        }
    }
    return true;
}

/**
 * @brief Translate a block's start to its offset after the local input method overlay.
 * @param index Valid paragraph block index.
 * @return UTF-16 offset in the displayed document.
 */
std::size_t TextBlockLayout::GetDisplayBlockStart(std::size_t index) const noexcept {
    const auto first = ranges_[index].first;
    if (preedit_ && index > preedit_->index_) {
        const auto [baseFirst, baseLast] = ranges_[preedit_->index_];
        return first - (baseLast - baseFirst) + preedit_->text_.size();
    }
    return first;
}

/**
 * @brief Invalidate visual line counts for an edited block and any inherited style changes.
 * @param index Earliest changed block.
 */
void TextBlockLayout::InvalidateVisualLinesFrom(std::size_t index) noexcept {
    cached_block_.reset();
    if (visual_line_prefix_.size() > index + 1) {
        visual_line_prefix_.resize(index + 1);
    }
}

/**
 * @brief Invalidate accumulated line counts without throwing away unchanged shapes.
 * @param offset First source unit affected by formatting.
 */
void TextBlockLayout::InvalidatePresentation(std::size_t offset) noexcept {
    if (!ranges_.empty()) {
        const auto next = std::ranges::upper_bound(
            ranges_, offset, {}, [](const auto& range) { return range.first; });
        InvalidateVisualLinesFrom(static_cast<std::size_t>(std::prev(next) - ranges_.begin()));
    }
}

/**
 * @brief Add the exact line count of the next pending block to the visual index.
 * @return True when the next block was shaped or reused successfully.
 */
bool TextBlockLayout::AppendVisualLineCount() {
    const auto index = visual_line_prefix_.size() - 1;
    if (index == ranges_.size()) {
        return false;
    }
    if (const auto block = Shape(index, false); block.paragraph_) {
        visual_line_prefix_.push_back(
            visual_line_prefix_.back() + block.paragraph_->GetVisualLineCount());
        return true;
    }
    return false;
}

/**
 * @brief Locate a global visual line and include the separator before the next block.
 * @param query Whether to resolve a line number or a display UTF-16 offset.
 * @param position Zero-based value in the display document.
 * @return Exact display coordinates when the line is available.
 */
std::optional<AccessibilityTextLine> TextBlockLayout::GetVisualLine(
    AccessibilityTextLineQuery query,
    std::size_t                position) {
    if (ranges_.empty()) {
        return {};
    }
    if (visual_line_prefix_.empty()) {
        visual_line_prefix_.push_back(0);
    }

    std::size_t index;
    if (query == AccessibilityTextLineQuery::OFFSET) {
        index = FindBlock(position);
        while (visual_line_prefix_.size() <= index) {
            if (!AppendVisualLineCount()) {
                return {};
            }
        }
    } else {
        while (visual_line_prefix_.back() <= position) {
            if (!AppendVisualLineCount()) {
                return {};
            }
        }
        index = std::ranges::upper_bound(visual_line_prefix_, position) -
                visual_line_prefix_.begin() - 1;
    }

    const auto block = Shape(index, false);
    if (!block.paragraph_) {
        return {};
    }
    const auto local = query == AccessibilityTextLineQuery::OFFSET
                           ? std::min(position, block.last_) - block.first_
                           : position - visual_line_prefix_[index];
    auto       line  = block.paragraph_->GetVisualLine(query, local, block.last_ - block.first_);
    if (line) {
        line->first_ += block.first_;
        line->last_ += block.first_;
        if (line->number_ + 1 == block.paragraph_->GetVisualLineCount() &&
            index + 1 < ranges_.size()) {
            line->last_ = GetDisplayBlockStart(index + 1);
        }
        line->number_ += visual_line_prefix_[index];
    }
    return line;
}

/**
 * @brief Reuse recently shaped text or shape one block and optionally index its height.
 * @param index Block to access in document order.
 * @param measureHeight True to update the scrolling layout's measured height.
 * @return Borrowed shape with current bounds.
 */
TextBlockLayout::Block TextBlockLayout::Shape(std::size_t index, bool measureHeight) {
    auto [first, end] = ranges_[index];
    const auto source = first;
    auto       text   = std::u16string_view(text_).substr(first, end - first);
    if (preedit_) {
        if (index == preedit_->index_) {
            text = preedit_->text_;
        }
        first = GetDisplayBlockStart(index);
    }
    const auto last    = first + text.size();
    const auto context = context_ ? context_(source, first, last) : std::u16string_view{};

    /*
     * Caret, viewport and paint can all request the same large paragraph in one frame.
     */
    const bool sameBlock = cached_block_ == index && shapes_.front().first.second == context;
    const auto matches   = [&](const auto& shape) {
        return shape.first.first == text && shape.first.second == context;
    };
    const auto hit = sameBlock ? shapes_.begin() : std::ranges::find_if(shapes_, matches);
    std::optional<skia::textlayout::ParagraphStyle> configured;
    float                                           indent = 0;
    if (hard_lines_ && configure_) {
        configured = style_;
        indent     = std::clamp(configure_(*configured, source), 0.f, std::max(0.f, width_ - 1.f));
    }
    const auto& effective = configured ? *configured : style_;
    const auto  left =
        effective.getTextDirection() == skia::textlayout::TextDirection::kLtr ? indent : 0.f;
    const auto wrapWidth   = width_ - indent;
    const auto layoutWidth = effective.getApplyRoundingHack() ? std::floor(wrapWidth) : wrapWidth;
    if (hit != shapes_.end()) {
        if (hit->second.Get()->getMaxWidth() != layoutWidth) {
            hit->second.Layout(wrapWidth);
        }
        shapes_.splice(shapes_.begin(), shapes_, hit);
    } else {
        cached_block_.reset();
        auto builder = skia::textlayout::ParagraphBuilder::make(
            effective, GetTextFonts(text.size() < kLargeEditorTextLength), GetTextUnicode());
        if (!builder) {
            return {nullptr, first, last, static_cast<float>(heights_.GetTop(index))};
        }
        if (text.size() >= kLargeEditorTextLength) {
            /*
             * Release stale large shapes before allocating another glyph and line index.
             */
            auto        spare = kLargeShapeBudget - std::min(kLargeShapeBudget, text.size());
            std::size_t large = 1;
            shapes_.remove_if([&](const auto& shape) {
                const auto size = shape.first.first.size();
                if (size < kLargeEditorTextLength) {
                    return false;
                }
                if (size > spare || large >= kLargeShapeLimit) {
                    return true;
                }
                spare -= size;
                ++large;
                return false;
            });
        }
        std::u16string owned(text);
        if (append_) {
            append_(*builder, owned, effective.getTextStyle(), context, first);
        } else {
            builder->addText(owned);
        }
        auto paragraph = builder->Build();
        paragraph->layout(wrapWidth);
        shapes_.emplace_front(
            ShapeKey(std::move(owned), std::u16string(context)), std::move(paragraph));
        if (shapes_.size() > kShapeLimit) {
            shapes_.pop_back();
        }
    }
    cached_block_   = index;
    auto& paragraph = shapes_.front().second;
    if (measureHeight) {
        const auto height = std::max(
            {1.f, paragraph.Get()->getHeight(), style_.getTextStyle().getFontSize() * 1.25f});
        if (heights_.GetHeight(index) != height) {
            static_cast<void>(heights_.SetRange(index, std::span(&height, 1)));
        }
    }
    return {&paragraph, first, last, static_cast<float>(heights_.GetTop(index)), left};
}

/**
 * @brief Read the current logical scroll extent.
 * @return Height including estimates for blocks that have not been laid out.
 */
float TextBlockLayout::GetHeight() const noexcept {
    return static_cast<float>(heights_.GetTop(ranges_.size()));
}

/**
 * @brief Locate a block without creating or measuring a Skia paragraph.
 * @param position UTF-16 offset in the display text.
 * @return Index of the containing block in document order.
 */
std::size_t TextBlockLayout::FindBlock(std::size_t position) const noexcept {
    if (preedit_) {
        const auto [first, last] = ranges_[preedit_->index_];
        const auto displayEnd    = first + preedit_->text_.size();
        if (position > displayEnd) {
            position = position - displayEnd + last;
        } else if (position >= first) {
            return preedit_->index_;
        }
    }
    return FindBaseBlock(position);
}

/**
 * @brief Locate the base document range containing a position.
 * @param position UTF-16 offset before applying preedit.
 * @return Index of the containing block in document order.
 */
std::size_t TextBlockLayout::FindBaseBlock(std::size_t position) const noexcept {
    const auto next = std::ranges::upper_bound(
        ranges_, position, {}, [](const auto& range) { return range.first; });
    return static_cast<std::size_t>(next - ranges_.begin() - 1);
}

/**
 * @brief Test viewport overlap using existing measured or estimated block bounds.
 * @param position UTF-16 offset in the display text.
 * @param top Inclusive viewport top in document coordinates.
 * @param bottom Exclusive viewport bottom in document coordinates.
 * @return True when the block overlaps the viewport.
 */
bool TextBlockLayout::IsBlockVisible(std::size_t position, float top, float bottom) const noexcept {
    const auto index = FindBlock(position);
    return heights_.GetTop(index) < bottom && heights_.GetTop(index + 1) > top;
}

/**
 * @brief Locate a shaped block by its committed display position.
 * @param position UTF-16 offset in the display text.
 * @return Shaped block with the current measured bounds.
 */
TextBlockLayout::Block TextBlockLayout::GetBlockAt(std::size_t position) {
    return Shape(FindBlock(position));
}

/**
 * @brief Locate a shaped block by its vertical coordinate.
 * @param y Logical document coordinate.
 * @return Shaped block containing the coordinate, clamped to the document.
 */
TextBlockLayout::Block TextBlockLayout::GetBlockAtY(float y) {
    return Shape(std::min(heights_.Find(std::max(0.f, y), false), ranges_.size() - 1));
}

/**
 * @brief Measure visible blocks while keeping the starting block anchored.
 * @param y Proposed vertical offset.
 * @param height Viewport height in logical pixels.
 * @return Corrected viewport offset after measurement.
 */
float TextBlockLayout::PrepareViewport(float y, float height) {
    y                 = std::clamp(y, 0.f, std::max(0.f, GetHeight() - height));
    const auto index  = std::min(heights_.Find(y, false), ranges_.size() - 1);
    const auto within = std::max(0., y - heights_.GetTop(index));
    const auto first  = Shape(index);
    y                 = first.top_ +
        static_cast<float>(std::min(within, std::max(0., heights_.GetHeight(index) - 1.)));
    for (auto next = index + 1; next < ranges_.size() && heights_.GetTop(next) < y + height;
         ++next) {
        static_cast<void>(Shape(next));
    }
    return std::clamp(y, 0.f, std::max(0.f, GetHeight() - height));
}

/**
 * @brief Replace final block estimates until the end viewport is fully measured.
 * @param height Height of the visible text viewport.
 */
void TextBlockLayout::MeasureTail(float height) {
    double measured = 0;
    for (auto index = ranges_.size(); index > 0 && measured < height;) {
        static_cast<void>(Shape(--index));
        measured += heights_.GetHeight(index);
    }
}

/**
 * @brief Visit only blocks intersecting a viewport in document order.
 * @param y Top of the viewport in document coordinates.
 * @param height Logical viewport height.
 * @param visit Callback receiving each borrowed shape.
 */
void TextBlockLayout::Visit(float y, float height, const std::function<void(Block)>& visit) {
    for (auto index = heights_.Find(std::max(0.f, y), false);
         index < ranges_.size() && heights_.GetTop(index) < y + height;
         ++index) {
        if (const auto block = Shape(index); block.paragraph_) {
            visit(block);
        }
    }
}

}
