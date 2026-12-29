/**
 * @file text-layout.h
 * @brief Shares native fonts and ICU shaping across Skia text views.
 */

#ifndef NXR_UI_RENDERER_TEXT_TEXT_LAYOUT_H
#define NXR_UI_RENDERER_TEXT_TEXT_LAYOUT_H

#include "include/core/SkRefCnt.h"
#include "include/core/SkFontStyle.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

class SkUnicode;
class SkTypeface;

namespace skia::textlayout {
class FontCollection;
class Paragraph;
class TextStyle;
}

namespace XOS::UI::Detail {

/**
 * @brief Optional typography shared by labels and text editors.
 */
struct TextAppearance {
    /**
     * @brief Installed font family name, empty to use system fallback.
     */
    std::string family_;

    /**
     * @brief Skia width-neutral font weight.
     */
    int weight_ = SkFontStyle::kNormal_Weight;

    /**
     * @brief Upright, italic or oblique face preference.
     */
    SkFontStyle::Slant slant_ = SkFontStyle::kUpright_Slant;

    /**
     * @brief Extra horizontal space between adjacent characters.
     */
    float letter_spacing_ = 0;

    /**
     * @brief Line advance used when positioning successive baselines.
     */
    float line_height_ = 0;  // 0 follows font metrics.

    /**
     * @brief Whether the line height is expressed relative to the font size.
     */
    bool relative_height_ = false;
};

/**
 * @brief Parse one shared typography property and preserve the old value on failure.
 * @param appearance Optional per-view preferences, allocated for accepted properties.
 * @param name Declarative attribute name.
 * @param value UTF-8 value.
 * @param changed Whether the previous state changed.
 * @return True or false for a typography attribute, or no value when unknown.
 */
[[nodiscard]] std::optional<bool> SetTextAppearance(
    std::unique_ptr<TextAppearance>& appearance,
    std::string_view                 name,
    std::string_view                 value,
    bool*                            changed = nullptr);

/**
 * @brief Apply configured typography while retaining system font fallback.
 * @param style Skia style used during paragraph construction.
 * @param appearance Borrowed per-view preferences, or null for defaults.
 */
void ApplyTextAppearance(skia::textlayout::TextStyle& style, const TextAppearance* appearance);

/**
 * @brief Resolve a stable cap height from the primary UI font rather than the current text.
 * @param style Configured font family, size and weight.
 * @return Cap height in logical pixels, with a proportional fallback for fonts without metrics.
 */
[[nodiscard]] float GetTextCapHeight(const skia::textlayout::TextStyle& style);

/**
 * @brief Limit editor selection geometry to lines that can intersect the text viewport.
 * @param paragraph Laid-out editor paragraph with default line height behavior.
 * @param first Inclusive selection start in paragraph-local UTF-16 units.
 * @param last Exclusive selection end in paragraph-local UTF-16 units.
 * @param top Inclusive viewport top relative to the paragraph.
 * @param bottom Exclusive viewport bottom relative to the paragraph.
 * @return Selection offsets narrowed only across whole wrapped lines.
 */
[[nodiscard]] std::pair<std::size_t, std::size_t> GetVisibleSelectionRange(
    skia::textlayout::Paragraph& paragraph,
    std::size_t                  first,
    std::size_t                  last,
    float                        top,
    float                        bottom);

/**
 * @brief Get the shared system font collection and fallback cache.
 * @param cacheParagraphs True to keep shaped paragraphs in Skia's shared cache.
 * @return Font collection shared by text views.
 */
[[nodiscard]] sk_sp<skia::textlayout::FontCollection> GetTextFonts(bool cacheParagraphs = true);

/**
 * @brief Shape an explicit physical face with normal system fallback for missing glyphs.
 * @param style Appearance settings for the control.
 * @param face Face.
 * @return Font collection for the selected typefaces.
 */
[[nodiscard]] sk_sp<skia::textlayout::FontCollection> MakeFaceFonts(
    skia::textlayout::TextStyle& style,
    sk_sp<SkTypeface>            face);

/**
 * @brief Get the Unicode provider used for shaping and grapheme segmentation.
 * @return Shared Skia ICU provider.
 */
[[nodiscard]] sk_sp<SkUnicode> GetTextUnicode();

}

#endif
