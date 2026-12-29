/**
 * @file rich-line-style.h
 * @brief Native paragraph presentation shared by the rich editor and viewer.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_LINE_STYLE_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_LINE_STYLE_H

#include "include/core/SkColor.h"

#include <cstddef>
#include <cstdint>
#include <optional>

class SkCanvas;
struct SkPoint;

namespace XOS::Common {
class Value;
}

namespace skia::textlayout {
class Paragraph;
struct ParagraphStyle;
}

namespace XOS::UI {

/**
 * @brief Logical alignment of a hard line.
 */
enum class RichLineAlignment : std::uint8_t {
    /**
     * @brief Inherit the control's default alignment.
     */
    INHERIT,

    /**
     * @brief Align to the left edge.
     */
    LEFT,

    /**
     * @brief Align to the right edge.
     */
    RIGHT,

    /**
     * @brief Center each visual line.
     */
    CENTER,

    /**
     * @brief Distribute spaces within wrapped lines.
     */
    JUSTIFY,
};

/**
 * @brief Decoration preceding a list paragraph.
 */
enum class RichListMarker : std::uint8_t {
    /**
     * @brief Ordinary paragraph.
     */
    NONE,

    /**
     * @brief Bulleted item.
     */
    BULLET,

    /**
     * @brief Numbered item.
     */
    ORDERED,

    /**
     * @brief Unchecked checklist item.
     */
    UNCHECKED,

    /**
     * @brief Checked checklist item.
     */
    CHECKED,
};

/**
 * @brief Layout properties addressed by the terminating newline of a Delta paragraph.
 */
struct RichLineStyle {
    /**
     * @brief Compare line styles when retaining unchanged text blocks.
     * @return True when both values compare equal.
     */
    bool operator==(const RichLineStyle&) const = default;

    /**
     * @brief Explicit alignment within the paragraph's available width.
     */
    RichLineAlignment alignment_ = RichLineAlignment::INHERIT;

    /**
     * @brief List decoration at the leading edge.
     */
    RichListMarker list_ = RichListMarker::NONE;

    /**
     * @brief Heading level, from one to six. Zero uses the body font.
     */
    std::uint8_t heading_ = 0;

    /**
     * @brief Number of indentation levels.
     */
    std::uint8_t indent_ = 0;

    /**
     * @brief Right-to-left paragraph direction.
     */
    bool rtl_ = false;

    /**
     * @brief Indented quotation with a leading rule.
     */
    bool quote_ = false;

    /**
     * @brief Code paragraph using a monospace font.
     */
    bool code_ = false;

    /**
     * @brief Explicit ordered-list value. Empty continues the inferred sequence.
     */
    std::optional<std::uint32_t> ordinal_;

    /**
     * @brief Additional logical space after the paragraph.
     */
    float spacing_after_ = 0;

    /**
     * @brief Optional replacement for the default quote and list ink.
     */
    std::optional<SkColor> marker_color_;

    /**
     * @brief Optional horizontal rule drawn across this paragraph's content width.
     */
    std::optional<SkColor> rule_color_;
};

namespace Detail {

/**
 * @brief Decode supported paragraph attributes from a Delta newline.
 * @param attributes Delta attribute object.
 * @return Native hard-line presentation.
 */
[[nodiscard]] RichLineStyle ReadRichLineStyle(const Common::Value& attributes);

/**
 * @brief Apply the paragraph's formatting before constructing its Skia builder.
 * @param style Current inherited paragraph style.
 * @param line Explicit hard-line properties.
 * @return Leading indentation in logical pixels.
 */
[[nodiscard]] float ApplyRichLineStyle(
    skia::textlayout::ParagraphStyle& style,
    const RichLineStyle&              line);

/**
 * @brief Draw the leading list marker or quotation rule without adding text offsets.
 * @param canvas Destination canvas.
 * @param line Native hard-line properties.
 * @param paragraph Shaped line providing its baseline and wrap width.
 * @param origin Painted text origin.
 * @param ordinal One-based ordered list position.
 * @param rtl True when decorations belong at the right edge.
 */
void PaintRichLineMarker(
    SkCanvas&                    canvas,
    const RichLineStyle&         line,
    skia::textlayout::Paragraph& paragraph,
    SkPoint                      origin,
    std::size_t                  ordinal,
    bool                         rtl);

}

}

#endif
