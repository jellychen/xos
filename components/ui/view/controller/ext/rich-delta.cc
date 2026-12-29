/**
 * @file rich-delta.cc
 * @brief Implements the C++ Delta document codec and common Skia styling.
 */

#include "rich-delta.h"
#include "rich-strings.h"

#include "../../attr/attributes.h"
#include "../../../backend/unicode.h"
#include "common/json/codec.h"
#include "common/strings/base64.h"

#if defined(XOS_UI_HAS_ONETBB)
#include "common/threading/parallel.h"
#endif

#include "include/core/SkData.h"
#include "include/core/SkPaint.h"
#include "modules/skparagraph/include/TextStyle.h"

#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <utility>
#include <unordered_map>

namespace XOS::UI::Detail {
namespace {

using Common::Value;

/**
 * @brief Monotonic style identity independent of allocator address reuse.
 */
std::atomic<std::uint64_t> nextStyleIdentity{1};

/**
 * @brief Parse a Delta size stored as a number, CSS pixel value or Quill size name.
 * @param value Attribute value.
 * @return Positive logical pixel size when recognized.
 */
std::optional<float> ReadSize(const Value* value) {
    if (!value) {
        return {};
    }
    if (const auto* integer = value->GetScalar<std::int64_t>(); integer && *integer > 0) {
        return static_cast<float>(*integer);
    }
    if (const auto* pixels = value->GetScalar<double>()) {
        const auto size = static_cast<float>(*pixels);
        return size > 0 && std::isfinite(size) ? std::optional(size) : std::nullopt;
    }
    const auto* name = value->GetScalar<std::string>();
    if (!name) {
        return {};
    }
    if (*name == RichStrings::kSmall) {
        return 11.f;
    }
    if (*name == RichStrings::kLarge) {
        return 22.f;
    }
    if (*name == RichStrings::kHuge) {
        return 36.f;
    }
    std::string_view number = *name;
    if (number.ends_with(RichStrings::kPixelSuffix)) {
        number.remove_suffix(2);
    }
    const auto size = ParseNumber(number);
    return size && *size > 0 ? size : std::nullopt;
}

/**
 * @brief Decode a self-contained raster embed without I/O or external resource requests.
 * @param data Delta image URL.
 * @return Shared Skia image for a supported data URL.
 */
sk_sp<SkImage> DecodeImage(std::string_view data) {
    const auto separator = data.find(RichStrings::kBase64Separator);
    if (!data.starts_with(RichStrings::kRasterDataPrefix) || separator == std::string_view::npos) {
        return nullptr;
    }
    auto bytes = Common::DecodeBase64(data.substr(separator + 8), 16 * 1024 * 1024);
    if (!bytes) {
        return nullptr;
    }
    const auto& decoded = bytes.GetValue();
    auto        image =
        SkImages::DeferredFromEncodedData(SkData::MakeWithCopy(decoded.data(), decoded.size()));

    /*
     * Keep pathological raster dimensions from expanding the decode into an oversized allocation.
     */
    return image && image->width() <= 8192 && image->height() <= 8192 ? std::move(image) : nullptr;
}

/**
 * @brief Read a boolean Delta formatting flag.
 * @param attributes Original attribute object.
 * @param name Flag name.
 * @return True for an explicit boolean enable.
 */
bool HasFlag(const Value& attributes, std::string_view name) {
    const auto* enabled = attributes.FindScalar<bool>(name);
    return enabled && *enabled;
}

}

/**
 * @brief Retain the original style and resolve its native equivalent once.
 * @param attributes Original inline and line attributes.
 * @param embed Original object for a one-unit insertion.
 */
RichDeltaStyle::RichDeltaStyle(Value attributes, Value embed)
    : identity_(nextStyleIdentity.fetch_add(1, std::memory_order_relaxed)),
      attributes_(std::move(attributes)),
      embed_(std::move(embed)) {
    run_.line_      = ReadRichLineStyle(attributes_);
    run_.font_size_ = ReadSize(attributes_.Find(RichStrings::kSize));
    if (const auto* font = attributes_.FindScalar<std::string>(RichStrings::kFont)) {
        run_.font_family_ = *font;
    }
    if (HasFlag(attributes_, RichStrings::kCode)) {
        run_.font_family_ = RichStrings::kMonospace;
    }
    if (const auto* color = attributes_.FindScalar<std::string>(RichStrings::kColor)) {
        run_.color_ = ParseColor(*color);
    }
    if (const auto* background = attributes_.FindScalar<std::string>(RichStrings::kBackground)) {
        run_.highlight_ = ParseColor(*background);
    }
    if (const auto* link = attributes_.FindScalar<std::string>(RichStrings::kLink)) {
        run_.link_ = *link;
    }
    if (!run_.link_.empty() && !run_.color_) {
        run_.color_ = SkColorSetRGB(35, 93, 176);
    }
    run_.bold_          = HasFlag(attributes_, RichStrings::kBold);
    run_.italic_        = HasFlag(attributes_, RichStrings::kItalic);
    run_.underline_     = HasFlag(attributes_, RichStrings::kUnderline) || !run_.link_.empty();
    run_.strikethrough_ = HasFlag(attributes_, RichStrings::kStrike);
    if (const auto* script = attributes_.FindScalar<std::string>(RichStrings::kScript)) {
        run_.baseline_shift_ = *script == RichStrings::kSuperscript ? -.35f
                               : *script == RichStrings::kSubscript ? .2f
                                                                    : 0;
    }

    if (const auto* image = embed_.FindScalar<std::string>(RichStrings::kImageEmbed)) {
        run_.image_     = DecodeImage(*image);
        const auto* alt = attributes_.FindScalar<std::string>(RichStrings::kAlt);
        run_.text_      = alt ? *alt : RichStrings::kImageFallback;
        if (run_.image_) {
            const auto naturalWidth  = static_cast<float>(run_.image_->width());
            const auto naturalHeight = static_cast<float>(run_.image_->height());
            const auto width         = ReadSize(attributes_.Find(RichStrings::kWidth));
            const auto height        = ReadSize(attributes_.Find(RichStrings::kHeight));
            const auto w             = width.value_or(
                height ? *height * naturalWidth / naturalHeight : std::min(480.f, naturalWidth));
            run_.image_size_ = SkSize::Make(w, height.value_or(w * naturalHeight / naturalWidth));
        }
    } else if (const auto* formula = embed_.FindScalar<std::string>(RichStrings::kFormulaEmbed)) {
        run_.text_ = *formula;
    } else if (!embed_.IsNull()) {
        const auto* type = embed_.GetObject();
        run_.text_       = type && !type->entries_.empty()
                               ? RichStrings::kOpenBracket + type->entries_.begin()->first +
                               RichStrings::kCloseBracket
                               : RichStrings::kEmbedFallback;
    }
}

/**
 * @brief Parse ordered insert operations into one UTF-16 selection space.
 * @param json Delta object or operations array.
 * @param text Output UTF-16 string.
 * @param spans Output styled and embedded intervals.
 * @return True after validating every operation.
 */
bool ParseRichDelta(
    std::string_view            json,
    std::u16string&             text,
    std::vector<RichDeltaSpan>& spans) {
    const auto parsed = Common::ParseJson(json);
    if (!parsed) {
        return false;
    }
    const auto& document = parsed.GetValue();
    const auto* ops      = document.GetArray();
    if (!ops) {
        const auto* value = document.Find(RichStrings::kOps);
        ops               = value ? value->GetArray() : nullptr;
    }
    if (!ops) {
        return false;
    }
    std::u16string             result;
    std::vector<RichDeltaSpan> styles;
    styles.reserve(ops->size());

    /*
     * Compact repeated formatting to one immutable object and one shape identity.
     */
    constexpr std::size_t                                                  kSharedStyleLimit = 256;
    std::unordered_map<std::string, std::shared_ptr<const RichDeltaStyle>> sharedStyles;
    const auto                                                             resolveInline =
        [&](const Value& attributes) -> std::shared_ptr<const RichDeltaStyle> {
        if (attributes.GetObject()->entries_.size() <= 4) {
            auto key = Common::WriteJson(attributes);
            if (key && key.GetValue().size() <= 128) {
                if (const auto it = sharedStyles.find(key.GetValue()); it != sharedStyles.end()) {
                    return it->second;
                }
                if (sharedStyles.size() < kSharedStyleLimit) {
                    auto style = std::make_shared<RichDeltaStyle>(attributes);
                    sharedStyles.emplace(std::move(key.GetValue()), style);
                    return style;
                }
            }
        }
        return std::make_shared<RichDeltaStyle>(attributes);
    };
#if defined(XOS_UI_HAS_ONETBB)
    /*
     * Resolving ordinary typography is cheaper on the import thread. Batch the embeds,
     * whose image headers, base64 bytes and intrinsic sizes are independent.
     */
    const bool batchImages = ops->size() >= 1024;
    std::vector<std::pair<std::size_t, std::pair<const Value*, const Value*>>> pending;
#endif
    const auto appendStyle = [&](std::size_t first, const Value* attributes, const Value* embed) {
#if defined(XOS_UI_HAS_ONETBB)
        if (batchImages && embed) {
            pending.emplace_back(styles.size(), std::pair(attributes, embed));
            styles.push_back({first, result.size(), {}});
            return;
        }
#endif
        styles.push_back(
            {first,
             result.size(),
             std::make_shared<RichDeltaStyle>(
                 attributes ? *attributes : Value{}, embed ? *embed : Value{})});
    };
    for (const auto& op : *ops) {
        const auto* insert     = op.Find(RichStrings::kInsert);
        const auto* attributes = op.Find(RichStrings::kAttributes);
        if (!insert || op.Find(RichStrings::kRetain) || op.Find(RichStrings::kDelete) ||
            (attributes && !attributes->GetObject())) {
            return false;
        }
        const auto first = result.size();
        if (const auto* value = insert->GetScalar<std::string>()) {
            auto utf16 = ToUtf16(*value);
            if (utf16.empty() && !value->empty()) {
                return false;
            }
            result.append(utf16);
            if (attributes && !attributes->GetObject()->entries_.empty() &&
                result.size() != first) {
                styles.push_back({first, result.size(), resolveInline(*attributes)});
            }
        } else if (const auto* object = insert->GetObject();
                   object && object->entries_.size() == 1) {
            result.push_back(RichStrings::kObjectReplacement[0]);
            appendStyle(first, attributes, insert);
        } else {
            return false;
        }
        if (result.size() >= INT_MAX) {
            return false;
        }
    }
#if defined(XOS_UI_HAS_ONETBB)
    Common::Threading::ParallelFor(
        std::size_t{0},
        pending.size(),
        [&](std::size_t index) {
            const auto& [span, inputs]     = pending[index];
            const auto [attributes, embed] = inputs;
            styles[span].style_ =
                std::make_shared<RichDeltaStyle>(attributes ? *attributes : Value{}, *embed);
        },
        {.grain_size_ = 16, .max_concurrency_ = 6});
#endif
    text  = std::move(result);
    spans = std::move(styles);
    return true;
}

/**
 * @brief Serialize the complete document, preserving formatting and embed values.
 * @param text Committed text and UTF-16 placeholders.
 * @param spans Sorted nonoverlapping formatting.
 * @param terminalNewline True to ensure complete-document termination.
 * @return JSON document Delta.
 */
std::string WriteRichDelta(
    std::u16string_view            text,
    std::span<const RichDeltaSpan> spans,
    bool                           terminalNewline) {
    Value::Array ops;
    const auto   append = [&](Value insert, const Value& attributes = {}) {
        Value::Object op;
        op.entries_.emplace(RichStrings::kInsert, std::move(insert));
        if (const auto* object = attributes.GetObject(); object && !object->entries_.empty()) {
            op.entries_.emplace(RichStrings::kAttributes, attributes);
        }
        ops.emplace_back(std::move(op));
    };
    std::size_t cursor = 0;
    for (std::size_t index = 0; index < spans.size(); ++index) {
        const auto& span = spans[index];
        if (cursor < span.first_) {
            append(Value(ToUtf8(text.substr(cursor, span.first_ - cursor))));
        }
        cursor = span.last_;
        if (!span.style_->embed_.IsNull()) {
            append(span.style_->embed_, span.style_->attributes_);
            continue;
        }

        /*
         * Split spans introduced by history are one operation when their style is unchanged.
         */
        while (index + 1 < spans.size() && spans[index + 1].first_ == cursor &&
               spans[index + 1].style_ == span.style_) {
            cursor = spans[++index].last_;
        }
        append(
            Value(ToUtf8(text.substr(span.first_, cursor - span.first_))),
            span.style_->attributes_);
    }
    if (cursor < text.size()) {
        append(Value(ToUtf8(text.substr(cursor))));
    }
    if (terminalNewline && (text.empty() || text.back() != u'\n')) {
        append(Value(RichStrings::kNewline));
    }
    Value::Object document;
    document.entries_.emplace(RichStrings::kOps, Value(std::move(ops)));
    auto encoded = Common::WriteJson(Value(std::move(document)));
    return encoded ? std::move(encoded.GetValue()) : std::string{};
}

/**
 * @brief Turn styled UTF-16 intervals into the existing rich display run representation.
 * @param text Complete document.
 * @param spans Sorted styled intervals.
 * @return Native text and inline images.
 */
std::vector<RichTextRun> MakeRichTextRuns(
    std::u16string_view            text,
    std::span<const RichDeltaSpan> spans) {
    std::vector<RichTextRun> runs;
    std::size_t              cursor = 0;
    for (const auto& span : spans) {
        if (cursor < span.first_) {
            runs.push_back({.text_ = ToUtf8(text.substr(cursor, span.first_ - cursor))});
        }
        auto run = span.style_->run_;
        if (span.style_->embed_.IsNull()) {
            run.text_ = ToUtf8(text.substr(span.first_, span.last_ - span.first_));
        }
        runs.push_back(std::move(run));
        cursor = span.last_;
    }
    if (cursor < text.size()) {
        runs.push_back({.text_ = ToUtf8(text.substr(cursor))});
    }
    return runs;
}

/**
 * @brief Resolve the formatting applied to native editor and viewer glyph runs.
 * @param run Native typography overrides.
 * @param defaults Unstyled text metrics and colors.
 * @return Effective Skia style.
 */
skia::textlayout::TextStyle MakeRichSpanStyle(
    const RichTextRun&                 run,
    const skia::textlayout::TextStyle& defaults) {
    using namespace skia::textlayout;
    auto style = defaults;
    if (run.font_size_) {
        style.setFontSize(*run.font_size_);
    }
    if (run.baseline_shift_ != 0) {
        const auto size = style.getFontSize();
        style.setBaselineShift(size * run.baseline_shift_);
        style.setFontSize(size * .7f);
    }
    if (run.color_) {
        style.setColor(*run.color_);
    } else if (!run.link_.empty()) {
        style.setColor(SkColorSetRGB(35, 93, 176));
    }
    if (run.highlight_) {
        SkPaint background;
        background.setColor(*run.highlight_);
        style.setBackgroundPaint(background);
    }
    if (!run.font_family_.empty()) {
        style.setFontFamilies({SkString(run.font_family_.c_str())});
    }
    const auto font = defaults.getFontStyle();
    style.setFontStyle(SkFontStyle(
        run.bold_ ? SkFontStyle::kBold_Weight : font.weight(),
        font.width(),
        run.italic_ ? SkFontStyle::kItalic_Slant : font.slant()));
    style.setDecoration(
        static_cast<TextDecoration>(
            ((run.underline_ || !run.link_.empty()) ? TextDecoration::kUnderline
                                                    : TextDecoration::kNoDecoration) |
            (run.strikethrough_ ? TextDecoration::kLineThrough : TextDecoration::kNoDecoration)));
    return style;
}

}
