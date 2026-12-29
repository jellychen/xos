/**
 * @file markdown-style.h
 * @brief Defines native Markdown rendering roles and the application image resolver.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_STYLE_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_STYLE_H

#include "include/core/SkColor.h"
#include "include/core/SkImage.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace XOS::UI {

/**
 * @brief Resolves a decoded Markdown image destination to an application-owned raster asset.
 */
using MarkdownImageResolver = std::function<sk_sp<SkImage>(std::string_view destination)>;

/**
 * @brief Appearance of Markdown roles not covered by the inherited RichText typography.
 */
struct MarkdownStyle {
    /**
     * @brief Compare the style snapshot against the current Markdown appearance.
     * @return True when both values compare equal.
     */
    bool operator==(const MarkdownStyle&) const = default;

    /**
     * @brief Ink for interactive destinations.
     */
    SkColor link_color_ = 0xff235d90;

    /**
     * @brief Ink for code.
     */
    SkColor code_color_ = 0xff65451c;

    /**
     * @brief Background under inline code, code blocks and table headers.
     */
    SkColor code_background_ = 0xfff2efea;

    /**
     * @brief Ink for list markers, quotation lines and table dividers.
     */
    SkColor marker_color_ = 0xff6a737b;

    /**
     * @brief Ink for horizontal separators.
     */
    SkColor rule_color_ = 0xffd5d9dd;

    /**
     * @brief Installed font family used to display code.
     */

#if defined(__APPLE__)
    /**
     * @brief Typeface used for monospaced code spans.
     */
    std::string code_font_ = "Menlo";
#elif defined(_WIN32)
    /**
     * @brief Typeface used for monospaced code spans.
     */
    std::string code_font_ = "Consolas";
#else
    /**
     * @brief Typeface used for monospaced code spans.
     */
    std::string code_font_ = "DejaVu Sans Mono";
#endif

    /**
     * @brief Gap after ordinary paragraphs in logical pixels.
     */
    float paragraph_gap_ = 8;

    /**
     * @brief Optional body ink overriding the view's inherited RichText color.
     */
    std::optional<SkColor> body_color_;

    /**
     * @brief Optional body font size before heading scaling.
     */
    std::optional<float> body_size_;

    /**
     * @brief Optional installed body family. Empty retains the inherited family.
     */
    std::string body_font_;
};

}

#endif
