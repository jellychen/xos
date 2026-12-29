/**
 * @file rich-line-style.cc
 * @brief Resolves paragraph-level Delta formats for native Skia rendering.
 */

#include "rich-line-style.h"
#include "rich-strings.h"

#include "common/types/value.h"
#include "../../../backend/system-fonts.h"
#include "../../../renderer/control-glyph.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphStyle.h"

#include <algorithm>
#include <array>
#include <string>

namespace XOS::UI::Detail {
namespace {

using namespace skia::textlayout;

/**
 * @brief Read a bounded nonnegative integer attribute.
 * @param value Source attribute object.
 * @param name Property key.
 * @param limit Maximum supported value.
 * @return Zero or an in-range integer setting.
 */
std::uint8_t ReadLevel(const Common::Value& value, std::string_view name, std::int64_t limit) {
    const auto* number = value.FindScalar<std::int64_t>(name);
    return number ? static_cast<std::uint8_t>(std::clamp(*number, std::int64_t{0}, limit)) : 0;
}

}

/**
 * @brief Read the line-only attributes shared by both rich components.
 * @param attributes Source Delta object.
 * @return Resolved paragraph styles or inherited defaults.
 */
RichLineStyle ReadRichLineStyle(const Common::Value& attributes) {
    RichLineStyle line;
    line.heading_ = ReadLevel(attributes, RichStrings::kHeader, 6);
    line.indent_  = ReadLevel(attributes, RichStrings::kIndent, 8);
    if (const auto* align = attributes.FindScalar<std::string>(RichStrings::kAlign)) {
        if (*align == RichStrings::kLeft) {
            line.alignment_ = RichLineAlignment::LEFT;
        } else if (*align == RichStrings::kRight) {
            line.alignment_ = RichLineAlignment::RIGHT;
        } else if (*align == RichStrings::kCenter) {
            line.alignment_ = RichLineAlignment::CENTER;
        } else if (*align == RichStrings::kJustify) {
            line.alignment_ = RichLineAlignment::JUSTIFY;
        }
    }
    if (const auto* direction = attributes.FindScalar<std::string>(RichStrings::kDirection)) {
        line.rtl_ = *direction == RichStrings::kRtl;
    }
    if (const auto* list = attributes.FindScalar<std::string>(RichStrings::kList)) {
        if (*list == RichStrings::kOrdered) {
            line.list_ = RichListMarker::ORDERED;
        } else if (*list == RichStrings::kBullet) {
            line.list_ = RichListMarker::BULLET;
        } else if (*list == RichStrings::kChecked) {
            line.list_ = RichListMarker::CHECKED;
        } else if (*list == RichStrings::kUnchecked) {
            line.list_ = RichListMarker::UNCHECKED;
        }
    }
    if (const auto* quote = attributes.FindScalar<bool>(RichStrings::kBlockquote)) {
        line.quote_ = *quote;
    }
    if (const auto* code = attributes.Find(RichStrings::kCodeBlock)) {
        const auto* flag = code->GetScalar<bool>();
        line.code_       = (flag && *flag) || code->GetScalar<std::string>();
    }
    return line;
}

/**
 * @brief Configure wrapping, alignment and inherited fonts for one hard paragraph.
 * @param style Borrowed mutable Skia paragraph style.
 * @param line Line-only formatting.
 * @return Leading logical indentation.
 */
float ApplyRichLineStyle(ParagraphStyle& style, const RichLineStyle& line) {
    if (line.rtl_) {
        style.setTextDirection(TextDirection::kRtl);
        style.setTextAlign(TextAlign::kStart);
    }
    switch (line.alignment_) {
    case RichLineAlignment::LEFT:    style.setTextAlign(TextAlign::kLeft); break;
    case RichLineAlignment::RIGHT:   style.setTextAlign(TextAlign::kRight); break;
    case RichLineAlignment::CENTER:  style.setTextAlign(TextAlign::kCenter); break;
    case RichLineAlignment::JUSTIFY: style.setTextAlign(TextAlign::kJustify); break;
    case RichLineAlignment::INHERIT: break;
    }
    auto text = style.getTextStyle();
    if (line.heading_) {
        constexpr std::array<float, 6> scale{1.9f, 1.55f, 1.32f, 1.18f, 1.08f, 1.f};
        const auto                     face = text.getFontStyle();
        text.setFontSize(text.getFontSize() * scale[line.heading_ - 1]);
        text.setFontStyle(SkFontStyle(SkFontStyle::kBold_Weight, face.width(), face.slant()));
    }
    if (line.code_) {
        text.setFontFamilies({SkString(RichStrings::kMonospace)});
        SkPaint background;
        background.setColor(SkColorSetRGB(234, 239, 243));
        text.setBackgroundPaint(background);
    }
    style.setTextStyle(text);
    return 20.f * line.indent_ + (line.quote_ ? 14.f : 0.f) +
           (line.list_ != RichListMarker::NONE ? 36.f : 0.f);
}

/**
 * @brief Paint line decorations in the reserved leading layout region.
 * @param canvas Destination canvas.
 * @param line Line formatting.
 * @param paragraph Shaped block with its measured baseline.
 * @param origin Draw position of the text.
 * @param ordinal Number of this ordered item.
 * @param rtl Direction used for the marker.
 */
void PaintRichLineMarker(
    SkCanvas&            canvas,
    const RichLineStyle& line,
    Paragraph&           paragraph,
    SkPoint              origin,
    std::size_t          ordinal,
    bool                 rtl) {
    if (!line.quote_ && line.list_ == RichListMarker::NONE && !line.rule_color_) {
        return;
    }
    const auto edge = origin.x() + (rtl ? paragraph.getMaxWidth() : 0.f);
    SkPaint    paint;
    paint.setAntiAlias(true);
    if (line.rule_color_) {
        paint.setColor(*line.rule_color_);
        const auto y = origin.y() + paragraph.getHeight() / 2;
        canvas.drawLine(origin.x(), y, origin.x() + paragraph.getMaxWidth(), y, paint);
    }
    paint.setColor(line.marker_color_.value_or(SkColorSetRGB(107, 135, 149)));
    if (line.quote_) {
        const auto rule = edge + (rtl ? 8.f : -10.f);
        canvas.drawRect(SkRect::MakeXYWH(rule, origin.y(), 2.f, paragraph.getHeight()), paint);
    }
    const auto marker   = edge + (rtl ? 14.f : -14.f);
    const auto baseline = origin.y() + paragraph.getAlphabeticBaseline();
    switch (line.list_) {
    case RichListMarker::NONE:      break;
    case RichListMarker::BULLET:    canvas.drawCircle(marker, baseline - 5.f, 2.6f, paint); break;
    case RichListMarker::UNCHECKED:
    case RichListMarker::CHECKED:   {
        paint.setStyle(
            line.list_ == RichListMarker::UNCHECKED ? SkPaint::kStroke_Style
                                                    : SkPaint::kFill_Style);
        canvas.drawRoundRect(
            SkRect::MakeXYWH(marker - 5.f, baseline - 12.f, 10.f, 10.f), 2.f, 2.f, paint);
        if (line.list_ == RichListMarker::CHECKED) {
            const auto ink       = paint.getColor();
            const auto luminance = 3 * SkColorGetR(ink) + 6 * SkColorGetG(ink) + SkColorGetB(ink);
            DrawControlCheck(
                canvas,
                {marker, baseline - 7.f},
                luminance >= 1350 ? SK_ColorBLACK : SK_ColorWHITE);
        }
        break;
    }
    case RichListMarker::ORDERED: {
        const auto   fontManager = GetSystemFontManager();
        const SkFont font(
            fontManager ? fontManager->legacyMakeTypeface(nullptr, SkFontStyle{}) : nullptr, 13.f);
        const auto label = std::to_string(ordinal) + RichStrings::kOrderedSuffix;
        const auto width = font.measureText(label.data(), label.size(), SkTextEncoding::kUTF8);
        canvas.drawSimpleText(
            label.data(),
            label.size(),
            SkTextEncoding::kUTF8,
            rtl ? marker : marker + 5.f - width,
            baseline,
            font,
            paint);
        break;
    }
    }
}

}
