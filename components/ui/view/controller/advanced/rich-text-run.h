/**
 * @file rich-text-run.h
 * @brief Defines a styled text span or inline image in a RichText document.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_TEXT_RUN_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_TEXT_RUN_H

#include "rich-line-style.h"

#include "include/core/SkColor.h"
#include "include/core/SkImage.h"
#include "include/core/SkSize.h"

#include <optional>
#include <string>

namespace XOS::UI {

/**
 * @brief Text and typography overrides, or one inline image with its alternate text.
 */
struct RichTextRun {
    /**
     * @brief Check whether a replacement span has the same content and presentation.
     * @param other Source span to compare, including the identity of any shared raster image.
     * @return True when the shaped span and copied text can be reused.
     */
    bool operator==(const RichTextRun& other) const = default;

    /**
     * @brief UTF-8 text to shape, or alternate text to copy when image_ is set.
     */
    std::string text_;

    /**
     * @brief Installed font family, empty to inherit the view's family.
     */
    std::string font_family_;

    /**
     * @brief Optional hyperlink destination attached to the displayed run.
     */
    std::string link_;

    /**
     * @brief Logical font size, or the view default.
     */
    std::optional<float> font_size_;

    /**
     * @brief Glyph color, or the view default.
     */
    std::optional<SkColor> color_;

    /**
     * @brief Background highlight behind the glyphs, or empty to inherit.
     */
    std::optional<SkColor> highlight_;

    /**
     * @brief Baseline shift in em units. Negative values raise the glyphs.
     */
    float baseline_shift_ = 0;

    /**
     * @brief Whether to override the default weight with bold.
     */
    bool bold_ = false;

    /**
     * @brief Whether to override the default slant with italic.
     */
    bool italic_ = false;

    /**
     * @brief Whether to underline this span.
     */
    bool underline_ = false;

    /**
     * @brief Whether to draw a line through this span.
     */
    bool strikethrough_ = false;

    /**
     * @brief Paragraph presentation applied at hard breaks covered by this run.
     */
    RichLineStyle line_;

    /**
     * @brief Shared raster image placed at the text baseline, or null for a text span.
     */
    sk_sp<SkImage> image_;

    /**
     * @brief Logical image size. With one or both axes zero, use the intrinsic aspect ratio.
     */
    SkSize image_size_ = SkSize::Make(0, 0);
};

}

#endif
