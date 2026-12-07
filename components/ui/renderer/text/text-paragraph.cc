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
 * @brief Record Skia's original commands once and replay only those intersecting the clip.
 * @param canvas Borrowed destination canvas with the active text clip.
 * @param x Logical horizontal paragraph origin.
 * @param y Logical vertical paragraph origin.
 */
void TextParagraph::Paint(SkCanvas& canvas, float x, float y) {
    constexpr float kRecordingLimit = 0x1p30f;
    // A width seen only once during interactive resizing does not need a drawing index.
    if (std::exchange(rewrapped_, false) || paragraph_->lineNumber() < kIndexedLineCount ||
        paragraph_->getHeight() >= kRecordingLimit ||
        paragraph_->getLongestLine() >= kRecordingLimit) {
        paragraph_->paint(&canvas, x, y);
        return;
    }
    if (!drawing_) {
        // Record outside the wrap bounds to retain glyph overhangs and decoration endings.
        // The R-tree computes its own tight bound from the recorded operations.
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
