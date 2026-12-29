/**
 * @file rich-delta-edit.cc
 * @brief Converts relative Delta operations into one native document transaction.
 */

#include "rich-delta-edit.h"
#include "rich-strings.h"

#include "common/json/codec.h"
#include "../../../backend/unicode.h"

#include <algorithm>
#include <climits>

namespace XOS::UI::Detail {
namespace {

using Common::Value;

/**
 * @brief Overlay a retain operation's attributes, respecting explicit removals.
 * @param style Original span style, or null for plain text.
 * @param patch Attributes to overwrite or remove.
 * @return Immutable replacement style including the original attachment when present.
 */
std::shared_ptr<const RichDeltaStyle> PatchStyle(
    const std::shared_ptr<const RichDeltaStyle>& style,
    const Value*                                 patch) {
    if (!patch || patch->GetObject()->entries_.empty()) {
        return style;
    }
    Value::Object attributes;
    if (style && style->attributes_.GetObject()) {
        attributes = *style->attributes_.GetObject();
    }
    for (const auto& [name, value] : patch->GetObject()->entries_) {
        if (value.IsNull()) {
            attributes.entries_.erase(name);
        } else {
            attributes.entries_.insert_or_assign(name, value);
        }
    }
    return attributes.entries_.empty() && (!style || style->embed_.IsNull())
               ? nullptr
               : std::make_shared<RichDeltaStyle>(
                     Value(std::move(attributes)), style ? style->embed_ : Value{});
}

/**
 * @brief Append retained text and its formatting to the current replacement.
 * @param edit Active transaction.
 * @param text Original committed text.
 * @param styles Original styled intervals.
 * @param first Inclusive source offset.
 * @param last Exclusive source offset.
 * @param patch Optional format patch to apply within the interval.
 */
void AppendRetained(
    RichDeltaEdit&                 edit,
    std::u16string_view            text,
    std::span<const RichDeltaSpan> styles,
    std::size_t                    first,
    std::size_t                    last,
    const Value*                   patch) {
    const auto offset = edit.first_ + edit.text_.size();
    const auto add    = [&](std::size_t                                  from,
                         std::size_t                                  to,
                         const std::shared_ptr<const RichDeltaStyle>& previous) {
        if (auto style = PatchStyle(previous, patch)) {
            edit.spans_.push_back(
                {offset + (from - first), offset + (to - first), std::move(style)});
        }
    };
    auto span     = std::ranges::upper_bound(styles, first, {}, &RichDeltaSpan::last_);
    auto position = first;
    for (; span != styles.end() && span->first_ < last; ++span) {
        if (span->first_ > position) {
            add(position, span->first_, {});
        }
        const auto end = std::min(last, span->last_);
        add(std::max(position, span->first_), end, span->style_);
        position = end;
    }
    if (position < last) {
        add(position, last, {});
    }
    edit.text_.append(text.substr(first, last - first));
}

/**
 * @brief Append an inserted string or one supported model attachment.
 * @param edit Active transaction.
 * @param insert Delta insert value.
 * @param attributes Optional formatting object.
 * @return True when the insert represents valid document text or an attachment.
 */
bool AppendInsert(RichDeltaEdit& edit, const Value& insert, const Value* attributes) {
    const auto                            first = edit.first_ + edit.text_.size();
    std::shared_ptr<const RichDeltaStyle> style;
    if (const auto* string = insert.GetScalar<std::string>()) {
        auto units = ToUtf16(*string);
        if (units.empty() && !string->empty()) {
            return false;
        }
        edit.text_.append(units);
        if (!units.empty() && attributes && !attributes->GetObject()->entries_.empty()) {
            style = std::make_shared<RichDeltaStyle>(*attributes);
        }
    } else if (const auto* embed = insert.GetObject(); embed && embed->entries_.size() == 1) {
        edit.text_.push_back(RichStrings::kObjectReplacement[0]);
        style = std::make_shared<RichDeltaStyle>(attributes ? *attributes : Value{}, insert);
    } else {
        return false;
    }
    if (style) {
        edit.spans_.push_back({first, edit.first_ + edit.text_.size(), std::move(style)});
    }
    return edit.text_.size() < INT_MAX;
}

}

/**
 * @brief Validate a change stream and collect only its affected envelope.
 * @param json Delta object or operations array.
 * @param text Committed text.
 * @param styles Committed style intervals.
 * @return An edit that can be applied in a single transaction, or invalid input.
 */
std::optional<RichDeltaEdit> PlanRichDelta(
    std::string_view               json,
    std::u16string_view            text,
    std::span<const RichDeltaSpan> styles) {
    const auto parsed = Common::ParseJson(json);
    if (!parsed) {
        return {};
    }
    const auto& value  = parsed.GetValue();
    const auto* member = value.Find(RichStrings::kOps);
    const auto* ops    = member ? member->GetArray() : value.GetArray();
    if (!ops) {
        return {};
    }
    RichDeltaEdit              edit;
    std::size_t                cursor = 0;
    std::optional<std::size_t> consumed;
    const auto                 beginChange = [&] {
        if (!consumed) {
            edit.first_ = cursor;
        } else if (*consumed < cursor) {
            AppendRetained(edit, text, styles, *consumed, cursor, nullptr);
        }
        consumed = cursor;
    };
    for (const auto& op : *ops) {
        const auto* insert     = op.Find(RichStrings::kInsert);
        const auto* retain     = op.Find(RichStrings::kRetain);
        const auto* erase      = op.Find(RichStrings::kDelete);
        const auto* attributes = op.Find(RichStrings::kAttributes);
        if (static_cast<int>(insert != nullptr) + (retain != nullptr) + (erase != nullptr) != 1 ||
            (attributes && (!attributes->GetObject() || erase))) {
            return {};
        }
        if (insert) {
            beginChange();
            if (!AppendInsert(edit, *insert, attributes)) {
                return {};
            }
        } else {
            const auto* count = (retain ? retain : erase)->GetScalar<std::int64_t>();
            if (!count || *count <= 0 ||
                static_cast<std::uint64_t>(*count) > text.size() - cursor) {
                return {};
            }
            const auto end = cursor + static_cast<std::size_t>(*count);
            if (!IsUtf16Boundary(text, end)) {
                return {};
            }
            if (erase || attributes) {
                beginChange();
                if (retain) {
                    AppendRetained(edit, text, styles, cursor, end, attributes);
                }
                consumed = end;
            }
            cursor = end;
        }
        if (edit.text_.size() >= INT_MAX) {
            return {};
        }
    }
    if (consumed) {
        edit.erased_ = *consumed - edit.first_;
    }
    return edit;
}

/**
 * @brief Read a fragment's formatting without traversing preceding runs.
 * @param styles Committed intervals in document order.
 * @param first Inclusive fragment offset.
 * @param last Exclusive fragment offset.
 * @return Fragment-local spans.
 */
std::vector<RichDeltaSpan>
SliceRichStyles(std::span<const RichDeltaSpan> styles, std::size_t first, std::size_t last) {
    std::vector<RichDeltaSpan> result;
    auto span = std::ranges::upper_bound(styles, first, {}, &RichDeltaSpan::last_);
    for (; span != styles.end() && span->first_ < last; ++span) {
        result.push_back(
            {std::max(first, span->first_) - first,
             std::min(last, span->last_) - first,
             span->style_});
    }
    return result;
}

}
