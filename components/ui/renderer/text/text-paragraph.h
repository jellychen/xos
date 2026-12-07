/**
 * @file text-paragraph.h
 * @brief Owns a Skia paragraph and its optional indexed drawing commands.
 */

#ifndef NXR_UI_RENDERER_TEXT_TEXT_PARAGRAPH_H
#define NXR_UI_RENDERER_TEXT_TEXT_PARAGRAPH_H

#include "include/core/SkRefCnt.h"

#include <memory>

class SkCanvas;
class SkPicture;

namespace skia::textlayout {
class Paragraph;
}

namespace XOS::UI::Detail {

/**
 * @brief Keeps the painting index tied to the specific text and wrap width it contains.
 */
class TextParagraph final {
public:

    /**
     * @brief Create an empty layout slot.
     */
    TextParagraph() noexcept;

    /**
     * @brief Take ownership of a Skia paragraph.
     * @param paragraph Owned layout, or null for an empty slot.
     */
    explicit TextParagraph(std::unique_ptr<skia::textlayout::Paragraph> paragraph);

    /**
     * @brief Release the layout and any retained painting commands.
     */
    ~TextParagraph();

    /**
     * @brief Read the current layout for measurement, selection and hit testing.
     * @return Borrowed layout until the next reset, or null when empty.
     */
    [[nodiscard]] skia::textlayout::Paragraph* Get() const noexcept;

    /**
     * @brief Clear the layout and its drawing index.
     */
    void Reset() noexcept;

    /**
     * @brief Replace both the layout and any drawing commands from the previous text.
     * @param paragraph Owned replacement, or null to clear the slot.
     */
    void Reset(std::unique_ptr<skia::textlayout::Paragraph> paragraph) noexcept;

    /**
     * @brief Rewrap the paragraph and invalidate the previous drawing index.
     * @param width Logical wrap width in pixels.
     * @pre The slot contains a paragraph.
     */
    void Layout(float width);

    /**
     * @brief Paint using the destination clip to select commands for long paragraphs.
     * @param canvas Borrowed destination canvas with the active text clip.
     * @param x Logical horizontal paragraph origin.
     * @param y Logical vertical paragraph origin.
     * @pre The slot contains a laid-out paragraph.
     */
    void Paint(SkCanvas& canvas, float x, float y);

private:

    /**
     * @brief Source of shaped text and its precise geometry.
     */
    std::unique_ptr<skia::textlayout::Paragraph> paragraph_;

    /**
     * @brief Indexed Skia display list for the current wrap width, built on first draw.
     */
    sk_sp<SkPicture> drawing_;

    /**
     * @brief Defer indexing on the first paint after rewrap to avoid rebuilding during live resize.
     */
    bool rewrapped_ = false;
};

}

#endif
