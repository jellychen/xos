/**
 * @file text-layout.cc
 * @brief Loads desktop fonts and ICU shaping resources once.
 */

#include "text-layout.h"

#include "../../platform/system-fonts.h"

#include "include/core/SkFont.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkTypeface.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/TextStyle.h"
#include "modules/skunicode/include/SkUnicode_icu.h"

#include <charconv>
#include <cmath>

namespace XOS::UI::Detail {

/**
 * @brief Apply one font-family, font-weight or font-style property.
 * @param appearance Writable optional control typography.
 * @param name Case-sensitive property name.
 * @param value Resolved theme or XML value.
 * @return True or false for a recognized typography property, or no value otherwise.
 */
std::optional<bool> SetTextAppearance(
    std::unique_ptr<TextAppearance>& appearance,
    std::string_view                 name,
    std::string_view                 value) {
    const auto ensure = [&]() -> TextAppearance& {
        if (!appearance) {
            appearance = std::make_unique<TextAppearance>();
        }
        return *appearance;
    };
    if (name == "font-family") {
        ensure().family_ = value;
        return true;
    }
    if (name == "font-weight") {
        if (value.empty()) {
            return false;
        }
        int         weight = 0;
        const auto* end    = value.data() + value.size();
        const auto  parsed = std::from_chars(value.data(), end, weight);
        if (parsed.ec != std::errc{} || parsed.ptr != end || weight < 1 || weight > 1000) {
            return false;
        }
        ensure().weight_ = weight;
        return true;
    }
    if (name == "font-style") {
        if (value == "normal") {
            ensure().slant_ = SkFontStyle::kUpright_Slant;
        } else if (value == "italic") {
            ensure().slant_ = SkFontStyle::kItalic_Slant;
        } else if (value == "oblique") {
            ensure().slant_ = SkFontStyle::kOblique_Slant;
        } else {
            return false;
        }
        return true;
    }
    return {};
}

/**
 * @brief Add a preferred installed family and face style to the paragraph.
 * @param style Mutable Skia paragraph text style.
 * @param appearance Optional configured typography.
 */
void ApplyTextAppearance(skia::textlayout::TextStyle& style, const TextAppearance* appearance) {
    if (appearance) {
        if (!appearance->family_.empty()) {
            style.setTypeface(nullptr);
            style.setFontFamilies({SkString(appearance->family_.c_str())});
        }
        style.setFontStyle(
            SkFontStyle(appearance->weight_, SkFontStyle::kNormal_Width, appearance->slant_));
    }
}

/**
 * @brief Measure the design cap band used to center single-line editor text.
 * @param style Skia typography used to resolve the primary font.
 * @return Stable design cap height before the current text is shaped.
 */
float GetTextCapHeight(const skia::textlayout::TextStyle& style) {
    auto face = sk_ref_sp(style.getTypeface());
    if (!face) {
        const auto collection = GetTextFonts();
        const auto faces      = collection->findTypefaces(
            style.getFontFamilies(), style.getFontStyle(), style.getFontArguments());
        face = faces.empty() ? collection->defaultFallback() : faces.front();
    }
    if (face) {
        SkFontMetrics metrics;
        SkFont(face, style.getFontSize()).getMetrics(&metrics);
        const auto height = std::abs(metrics.fCapHeight);
        if (std::isfinite(height) && height > 0 && height <= style.getFontSize()) {
            return height;
        }
    }
    return style.getFontSize() * .7f;
}

/**
 * @brief Reuse a Skia font collection backed by the desktop's installed fonts.
 * @return Shared font collection.
 */
sk_sp<skia::textlayout::FontCollection> GetTextFonts() {
    static const auto kFonts = [] {
        auto collection = sk_make_sp<skia::textlayout::FontCollection>();
        collection->setDefaultFontManager(GetSystemFontManager());
        return collection;
    }();
    return kFonts;
}

/**
 * @brief Reuse the ICU backend for Skia Paragraph and text editing.
 * @return Shared Unicode library interface.
 */
sk_sp<SkUnicode> GetTextUnicode() {
    static const auto kUnicode = SkUnicodes::ICU::Make();
    return kUnicode;
}

}
