/**
 * @file label.h
 * @brief Declares a single-line text view with intrinsic Yoga measurement.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_LABEL_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_LABEL_H

#include "view/base/element.h"

#include "include/core/SkFont.h"

namespace skia::textlayout {
class Paragraph;
}

namespace XOS::UI {

namespace Detail {
struct TextAppearance;
}

/**
 * @brief Renders a UTF-8 text run with a Skia font.
 */
class Label : public Element {
public:

    /**
     * @brief Construct a label with the default desktop font.
     * @param text Initial UTF-8 text.
     */
    explicit Label(std::string_view text = {});

    /**
     * @brief Release the cached shaped paragraph.
     */
    ~Label() override;

    /**
     * @brief Set text, text-color, font-size or an inherited attribute.
     * @param name Component property name.
     * @param value UTF-8 attribute value.
     * @return True for a recognized valid property.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Replace the text and invalidate intrinsic sizing.
     * @param text UTF-8 text copied by the label.
     */
    void SetText(std::string_view text);

    /**
     * @brief Return the label's current text.
     * @return Borrowed UTF-8 text, valid until replacement.
     */
    [[nodiscard]] std::string_view GetText() const noexcept;

    /**
     * @brief Replace the typeface and logical font size.
     * @param font Skia font copied into the label.
     */
    void SetFont(const SkFont& font);

    /**
     * @brief Set the logical font size without changing the configured typeface.
     * @param size Positive finite size in logical pixels.
     * @return True when the size is valid.
     */
    virtual bool SetFontSize(float size);

    /**
     * @brief Read the current logical font size.
     * @return Text size in logical pixels before device scaling.
     */
    [[nodiscard]] float GetFontSize() const noexcept;

    /**
     * @brief Update the text paint color.
     * @param color New sRGB text color.
     */
    void SetTextColor(SkColor color) noexcept;

    /**
     * @brief Show an ellipsis when a single line exceeds its display width.
     * @param enabled True to truncate the rendered line at a shaped text boundary.
     */
    void SetTextEllipsis(bool enabled) noexcept;

protected:

    /**
     * @brief Identify this control to a native accessibility client.
     * @return The role matching this control's interaction.
     */
    [[nodiscard]] AccessibilityRole GetAccessibilityRole() const noexcept override;

    /**
     * @brief Supply this control's current accessible text or state.
     * @param node Snapshot receiving the control's public properties.
     */
    void DescribeAccessibility(AccessibilityNode& node) const override;

    /**
     * @brief Measure the styled text.
     * @return Logical width and line height.
     */
    [[nodiscard]] SkSize MeasureContent() const override;

    /**
     * @brief Reflow wrapped text within a supplied Yoga width.
     * @param width Optional logical content width.
     * @return Measured text dimensions.
     */
    [[nodiscard]] SkSize MeasureContentForWidth(std::optional<float> width) const override;

    /**
     * @brief Draw text with a vertically centered baseline.
     * @param canvas Borrowed local canvas.
     * @param bounds Element-local bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Draw the label in a specified local rectangle.
     * @param canvas Borrowed local canvas.
     * @param bounds Area in which to align the text.
     * @param centerHorizontally Whether to center the text instead of starting at the left edge.
     */
    void DrawText(SkCanvas& canvas, const SkRect& bounds, bool centerHorizontally) const;

    /**
     * @brief Horizontal alignment override for the shaped line.
     */
    enum class Alignment {
        /**
         * @brief Honor the default of the drawing component.
         */
        AUTOMATIC,

        /**
         * @brief Align to the left edge of the text rectangle.
         */
        LEFT,

        /**
         * @brief Center the text rectangle on the horizontal axis.
         */
        CENTER,

        /**
         * @brief Align to the right edge of the text rectangle.
         */
        RIGHT,
    };

    /** @brief Return the authored horizontal alignment for derived controls. */
    [[nodiscard]] Alignment GetHorizontalAlignment() const noexcept {
        return alignment_;
    }

private:

    /**
     * @brief Shape the current text and lay it out only when its width changes.
     * @param width Logical line width.
     */
    void EnsureParagraph(float width) const;

    /**
     * @brief Cached paragraph, retained across layout and paints.
     */
    mutable std::unique_ptr<skia::textlayout::Paragraph> paragraph_;

    /**
     * @brief Owned UTF-8 label text.
     */
    std::string text_;

    /**
     * @brief Font used for measurement and drawing.
     */
    SkFont font_;

    /**
     * @brief ARGB color used to paint glyphs.
     */
    SkColor text_color_ = SkColorSetRGB(28, 31, 38);

    /**
     * @brief Optional caption color while the view is disabled.
     */
    std::optional<SkColor> disabled_text_color_;

    /**
     * @brief Ink used by the cached paragraph.
     */
    mutable SkColor paragraph_color_ = SK_ColorTRANSPARENT;

    /**
     * @brief Optional family, weight and slant applied before shaping.
     */
    std::unique_ptr<Detail::TextAppearance> appearance_;

    /**
     * @brief Configured line alignment, or the drawing component's default.
     */
    Alignment alignment_ = Alignment::AUTOMATIC;

    /**
     * @brief Width used for the retained layout of the most recent paragraph.
     */
    mutable float paragraph_width_ = 0;

    /**
     * @brief Writing direction used to shape the cached paragraph.
     */
    mutable YGDirection paragraph_direction_ = YGDirectionInherit;

    /**
     * @brief True to wrap within the measured or painted width.
     */
    bool wrap_ = false;

    /**
     * @brief True to ellipsize the single-line display without changing its intrinsic width.
     */
    bool text_ellipsis_ = false;
};

}

#endif
