/**
 * @file text-layout.cc
 * @brief Loads desktop fonts and ICU shaping resources once.
 */

#include "text-layout.h"

#include "../../backend/system-fonts.h"

#include "include/core/SkFont.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkTypeface.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/TextStyle.h"
#include "modules/skparagraph/include/TypefaceFontProvider.h"
#include "modules/skunicode/include/SkUnicode_icu.h"

#include "../../view/attr/attributes.h"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace XOS::UI::Detail {

/**
 * @brief Apply a shared font or paragraph property.
 * @param appearance Writable optional control typography.
 * @param name Case-sensitive property name.
 * @param value Resolved theme or XML value.
 * @param changed Whether the previous state changed.
 * @return True or false for a recognized typography property, or no value otherwise.
 */
std::optional<bool> SetTextAppearance(
    std::unique_ptr<TextAppearance>& appearance,
    std::string_view                 name,
    std::string_view                 value,
    bool*                            changed) {
    if (changed) {
        *changed = false;
    }
    const auto assign = [&](auto member, const auto& next) {
        if (appearance && (*appearance).*member == next) {
            return;
        }
        if (!appearance) {
            appearance = std::make_unique<TextAppearance>();
        }
        (*appearance).*member = next;
        if (changed) {
            *changed = true;
        }
    };
    if (name == "font-family") {
        assign(&TextAppearance::family_, value);
        return true;
    }
    if (name == "letter-spacing" || name == "line-height") {
        const bool line    = name == "line-height";
        const bool percent = line && value.ends_with('%');
        const bool normal  = value == "normal";
        if (percent || value.ends_with("px")) {
            value.remove_suffix(percent ? 1 : 2);
        }
        const auto amount = normal ? std::optional(0.f) : ParseNumber(value);
        if (!amount || (line && !normal && *amount <= 0)) {
            return false;
        }
        if (line) {
            assign(&TextAppearance::line_height_, percent ? *amount / 100 : *amount);
            assign(&TextAppearance::relative_height_, percent);
        } else {
            assign(&TextAppearance::letter_spacing_, *amount);
        }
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
        assign(&TextAppearance::weight_, weight);
        return true;
    }
    if (name == "font-style") {
        if (value == "normal") {
            assign(&TextAppearance::slant_, SkFontStyle::kUpright_Slant);
        } else if (value == "italic") {
            assign(&TextAppearance::slant_, SkFontStyle::kItalic_Slant);
        } else if (value == "oblique") {
            assign(&TextAppearance::slant_, SkFontStyle::kOblique_Slant);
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
        style.setLetterSpacing(appearance->letter_spacing_);
        if (appearance->line_height_ > 0 && style.getFontSize() > 0) {
            const float scale = appearance->relative_height_
                                    ? appearance->line_height_
                                    : appearance->line_height_ / style.getFontSize();
            if (std::isfinite(scale)) {
                style.setHeight(scale);
                style.setHeightOverride(true);
                style.setHalfLeading(true);
            }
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
 * @brief Binary search line baselines before asking Skia for selection rectangles.
 * @param paragraph Laid-out editor paragraph with default line height behavior.
 * @param first Inclusive selection start in paragraph-local UTF-16 units.
 * @param last Exclusive selection end in paragraph-local UTF-16 units.
 * @param top Inclusive viewport top relative to the paragraph.
 * @param bottom Exclusive viewport bottom relative to the paragraph.
 * @return Selection range with offscreen lines omitted.
 */
std::pair<std::size_t, std::size_t> GetVisibleSelectionRange(
    skia::textlayout::Paragraph& paragraph,
    std::size_t                  first,
    std::size_t                  last,
    float                        top,
    float                        bottom) {
    const auto lines = static_cast<int>(paragraph.lineNumber());
    if (last <= first || last - first < 4096 || lines < 64) {
        return {first, last};
    }

    const auto findLine = [&](float y) {
        int lo = 0;
        int hi = lines;
        while (lo < hi) {
            const auto                    line = lo + (hi - lo) / 2;
            skia::textlayout::LineMetrics metrics;
            if (!paragraph.getLineMetricsAt(line, &metrics) || !std::isfinite(metrics.fBaseline)) {
                return -1;
            }
            if (metrics.fBaseline < y) {
                lo = line + 1;
            } else {
                hi = line;
            }
        }
        return lo;
    };
    const auto                    head = findLine(top - 1);
    const auto                    tail = findLine(bottom + 1);
    skia::textlayout::LineMetrics headMetrics;
    skia::textlayout::LineMetrics tailMetrics;

    /*
     * A line can meet the clip above or below its baseline. Include both edge lines and
     * give pixel rounding space on either side of the viewport.
     */
    if (head < 0 || tail < head ||
        !paragraph.getLineMetricsAt(std::max(0, head - 1), &headMetrics) ||
        !paragraph.getLineMetricsAt(std::min(lines - 1, tail), &tailMetrics)) {
        return {first, last};
    }
    const auto start = std::max(first, headMetrics.fStartIndex);
    const auto end   = std::min(last, tailMetrics.fEndIncludingNewline);
    return {start, std::max(start, end)};
}

/**
 * @brief Reuse a Skia font collection backed by the desktop's installed fonts.
 * @param cacheParagraphs True to use Skia's shared cache of shaped paragraphs.
 * @return Shared font collection.
 */
sk_sp<skia::textlayout::FontCollection> GetTextFonts(bool cacheParagraphs) {
    const auto create = [](bool cache) {
        auto collection = sk_make_sp<skia::textlayout::FontCollection>();
        collection->setDefaultFontManager(GetSystemFontManager());
        collection->getParagraphCache()->turnOn(cache);
        return collection;
    };
    if (cacheParagraphs) {
        static const auto kFonts = create(true);
        return kFonts;
    }
    static const auto kLargeParagraphFonts = create(false);
    return kLargeParagraphFonts;
}

/**
 * @brief Shape an explicit physical face with normal system fallback for missing glyphs.
 * @param style Appearance settings for the control.
 * @param face Face.
 * @return Font collection for the selected typefaces.
 */
sk_sp<skia::textlayout::FontCollection> MakeFaceFonts(
    skia::textlayout::TextStyle& style,
    sk_sp<SkTypeface>            face) {
    /*
     * SkParagraph resolves runs by family and style, even when setTypeface is set.
     * Keep the private alias out of the shared paragraph cache.
     */
    const SkString alias("ExplicitFace");
    auto           provider = sk_make_sp<skia::textlayout::TypefaceFontProvider>();
    provider->registerTypeface(face, alias);
    auto fonts = sk_make_sp<skia::textlayout::FontCollection>();
    fonts->setAssetFontManager(std::move(provider));
    fonts->setDefaultFontManager(GetSystemFontManager());
    fonts->getParagraphCache()->turnOn(false);
    style.setFontFamilies({alias});
    style.setFontStyle(face->fontStyle());
    style.setTypeface(std::move(face));
    return fonts;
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
