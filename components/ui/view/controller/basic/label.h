/**
 * @file label.h
 * @brief Declares a single-line text view with intrinsic Yoga measurement.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_LABEL_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_LABEL_H

#include "../../base/element.h"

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
     * @brief Controls whether the label opens a system application.
     */
    enum class Mode {
        /**
         * @brief Display plain text without external activation.
         */
        TEXT,

        /**
         * @brief Open an HTTP or HTTPS destination in the default browser.
         */
        URL,

        /**
         * @brief Open a compose window in the default email client.
         */
        EMAIL,
    };

    /**
     * @brief Single-line overflow. Filename keeps a short extension after the ellipsis.
     */
    enum class TextOverflow : unsigned char {
        /**
         * @brief Clip text overflow for the label.
         */
        CLIP,

        /**
         * @brief Mark truncated text with an ellipsis.
         */
        ELLIPSIS,

        /**
         * @brief Filename text overflow for the label.
         */
        FILENAME
    };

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
     * @brief Configure the ellipsis shown by default on single-line overflow.
     * @param enabled True to truncate the rendered line at a shaped text boundary.
     */
    void SetTextEllipsis(bool enabled) noexcept;

    /**
     * @brief Set the single-line overflow policy without changing the stored or accessible text.
     * @param overflow Overflow for text overflow.
     */
    void SetTextOverflow(TextOverflow overflow) noexcept;

    /**
     * @brief Set display-only, browser link or email link behavior.
     * @param mode Interaction mode.
     */
    void SetMode(Mode mode);

    /**
     * @brief Read the configured interaction mode.
     * @return Display-only, browser link or email link mode.
     */
    [[nodiscard]] Mode GetMode() const noexcept;

    /**
     * @brief Set the destination independently of the displayed caption.
     * @param target URL or email address. An empty value uses the full label text.
     */
    void SetLinkTarget(std::string_view target);

    /**
     * @brief Read the normalized destination used at activation time.
     * @return Borrowed URI, empty for plain text or an invalid target.
     */
    [[nodiscard]] std::string_view GetLinkTarget() const noexcept;

    /**
     * @brief Request that the current link open in the system handler.
     * @return True when the request was submitted. Disabled and invalid links do not activate.
     * @details Call on the UI thread. The link-activated event may cancel the default action.
     */
    bool OpenLink();

protected:

    /**
     * @brief Update the disabled ink.
     * @param color Color to apply.
     */
    void SetDisabledInk(SkColor color) {
        if (disabled_text_color_ == color) {
            return;
        }
        disabled_text_color_ = color;
        InvalidateAppearance();
    }

    /**
     * @brief Keep built-in control marks legible on the same disabled fill as their caption.
     * @param fallback Fallback.
     * @return Foreground color for disabled content.
     */
    [[nodiscard]] SkColor DisabledInk(SkColor fallback) const noexcept {
        return disabled_text_color_.value_or(fallback);
    }

    /**
     * @brief Initial ink before XML, theme or caller overrides.
     * @param color Color to apply.
     */
    void SetDefaultTextColor(SkColor color) noexcept {
        text_color_ = color;
    }

    /**
     * @brief Read the text color.
     * @return The current text color.
     */
    [[nodiscard]] SkColor GetTextColor() const noexcept;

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
     * @brief Capture and complete a primary click on an enabled link.
     * @param event Pointer event in label-local coordinates.
     * @return True when the label handles the gesture.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Activate a focused link from keyboard or accessibility input.
     * @param event Portable text input command.
     * @return True when the link consumes the command.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Include links in the default keyboard traversal order.
     * @return True when the label can receive keyboard focus by default.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override;

    /**
     * @brief Repaint the link's keyboard focus indicator.
     * @param focused Whether the label now owns focus.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Show the pointing hand over an enabled link.
     * @return Pointer for active destinations and the inherited cursor otherwise.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKind() const noexcept override;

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

    /**
     * @brief Return the authored horizontal alignment for derived controls.
     * @return The current horizontal alignment.
     */
    [[nodiscard]] Alignment GetHorizontalAlignment() const noexcept {
        return alignment_;
    }

private:

    /**
     * @brief Discard stale text metrics before the next layout pass.
     */
    void InvalidateTextLayout() noexcept;

    struct Link;

    /**
     * @brief Resolve the current link target after changes to its mode, caption or override.
     */
    void UpdateLink();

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
     * @brief Unconstrained dimensions of the current shaped paragraph, shared by layout and icon
     * alignment.
     */
    mutable SkSize natural_size_ = SkSize::Make(-1, 0);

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
     * @brief Default ink for active hyperlinks in both desktop appearances.
     */
    SkColor link_color_ = SkColorSetRGB(45, 124, 198);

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
     * @brief Whether explicit ink is active for the label.
     */
    bool explicit_ink_ = false;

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
     * @brief Optional optical alignment for short, single-line control captions.
     */
    bool ink_center_ = false;

    /**
     * @brief Optional ink midpoint used by the label when supplied.
     */
    mutable std::optional<float> ink_midpoint_;

    /**
     * @brief How the single line fits the available width at paint time.
     */
    TextOverflow overflow_ = TextOverflow::ELLIPSIS;

    /**
     * @brief Current link behavior, defaulting to passive text.
     */
    Mode mode_ = Mode::TEXT;

    /**
     * @brief Lazily allocated destinations for labels configured as links.
     */
    std::unique_ptr<Link> link_;

    /**
     * @brief True between a link's primary pointer press and its release or cancellation.
     */
    bool link_pressed_ = false;
};

}

#endif
