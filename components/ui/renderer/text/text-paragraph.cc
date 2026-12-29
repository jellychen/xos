/**
 * @file text-paragraph.cc
 * @brief Replays long paragraphs using a spatial index of Skia drawing commands.
 */

#include "text-paragraph.h"

#include "include/core/SkBBHFactory.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "modules/skparagraph/include/Paragraph.h"

#include <algorithm>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Keep short paragraphs on the direct paint path.
 */
constexpr std::size_t kIndexedLineCount = 512;

}

/**
 * @brief Start with no text layout or drawing index.
 */
TextParagraph::TextParagraph() noexcept = default;

/**
 * @brief Store the layout without eagerly building a painting index.
 * @param paragraph Owned layout, or null for an empty slot.
 */
TextParagraph::TextParagraph(std::unique_ptr<skia::textlayout::Paragraph> paragraph)
    : paragraph_(std::move(paragraph)) {
}

/**
 * @brief Release the layout and its drawing index.
 */
TextParagraph::~TextParagraph() = default;

/**
 * @brief Borrow the current layout without making a copy.
 * @return Current layout, or null until installed.
 */
skia::textlayout::Paragraph* TextParagraph::Get() const noexcept {
    return paragraph_.get();
}

/**
 * @brief Release the layout and drawing commands while keeping the slot reusable.
 */
void TextParagraph::Reset() noexcept {
    Reset(nullptr);
}

/**
 * @brief Clear drawing commands before replacing the associated layout.
 * @param paragraph Owned replacement, or null to clear the slot.
 */
void TextParagraph::Reset(std::unique_ptr<skia::textlayout::Paragraph> paragraph) noexcept {
    drawing_.reset();
    paragraph_ = std::move(paragraph);
    rewrapped_ = false;
}

/**
 * @brief Update exact wrapping while dropping commands positioned at the old width.
 * @param width Logical wrap width in pixels.
 */
void TextParagraph::Layout(float width) {
    rewrapped_ = paragraph_->lineNumber() >= kIndexedLineCount;
    drawing_.reset();
    paragraph_->layout(width);
}

/**
 * @brief Read the number of lines in the current laid-out paragraph.
 * @return One insertion line for empty text, or zero when there is no layout.
 */
std::size_t TextParagraph::GetVisualLineCount() const noexcept {
    return paragraph_ ? std::max<std::size_t>(1, paragraph_->lineNumber()) : 0;
}

/**
 * @brief Use wrapped line starts to resolve offsets including whitespace and document end.
 * @param query Whether to resolve a line number or a UTF-16 offset.
 * @param position Zero-based value within the paragraph.
 * @param length Paragraph length in UTF-16 code units.
 * @return A valid visual line and its paragraph-local UTF-16 span.
 */
std::optional<AccessibilityTextLine> TextParagraph::GetVisualLine(
    AccessibilityTextLineQuery query,
    std::size_t                position,
    std::size_t                length) const noexcept {
    const auto count = GetVisualLineCount();
    if (count == 0 ||
        (query == AccessibilityTextLineQuery::NUMBER ? position >= count : position > length)) {
        return {};
    }
    const auto startOf = [&](std::size_t line) {
        skia::textlayout::LineMetrics metrics;
        if (line == 0) {
            return std::size_t{0};
        }
        if (!paragraph_->getLineMetricsAt(static_cast<int>(line), &metrics)) {
            return length;
        }
        if (line + 1 == count && metrics.fStartIndex < length) {
            /*
             * Skia can report the last separator unit as the start of its empty terminal line.
             */
            const auto previous = paragraph_->getLineNumberAtUTF16Offset(length - 1);
            if (previous >= 0 && static_cast<std::size_t>(previous) < line) {
                return length;
            }
        }
        return std::min(metrics.fStartIndex, length);
    };
    auto number = position;
    if (query == AccessibilityTextLineQuery::OFFSET) {
        /*
         * Search leading offsets so line separators and empty terminal lines stay addressable.
         */
        std::size_t first = 0;
        auto        last  = count;
        while (first + 1 < last) {
            const auto middle = first + (last - first) / 2;
            if (startOf(middle) <= position) {
                first = middle;
            } else {
                last = middle;
            }
        }
        number = first;
    }
    return AccessibilityTextLine{number, startOf(number), startOf(number + 1)};
}

/**
 * @brief Record Skia's original commands once and replay only those intersecting the clip.
 * @param canvas Borrowed destination canvas with the active text clip.
 * @param x Logical horizontal paragraph origin.
 * @param y Logical vertical paragraph origin.
 */
void TextParagraph::Paint(SkCanvas& canvas, float x, float y) {
    constexpr float kRecordingLimit = 0x1p30f;

    /*
     * A width seen only once during interactive resizing does not need a drawing index.
     */
    if (std::exchange(rewrapped_, false) || paragraph_->lineNumber() < kIndexedLineCount ||
        paragraph_->getHeight() >= kRecordingLimit ||
        paragraph_->getLongestLine() >= kRecordingLimit) {
        paragraph_->paint(&canvas, x, y);
        return;
    }
    if (!drawing_) {
        /*
         * Record outside the wrap bounds to retain glyph overhangs and decoration endings.
         * The R-tree computes its own tight bound from the recorded operations.
         */
        SkPictureRecorder recorder;
        SkRTreeFactory    index;
        auto*             recording = recorder.beginRecording(
            SkRect::MakeLTRB(-kRecordingLimit, -kRecordingLimit, kRecordingLimit, kRecordingLimit),
            &index);
        paragraph_->paint(recording, 0, 0);
        drawing_ = recorder.finishRecordingAsPicture();
    }
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.translate(x, y);
    canvas.drawPicture(drawing_);
}

}
