/**
 * @file rich-editor.cc
 * @brief Implements native rich editing and viewport-local Skia presentation.
 */

#include "rich-editor.h"

#include "../../attr/attributes.h"
#include "common/json/codec.h"
#include "../../../backend/key-event.h"
#include "../../../backend/unicode.h"
#include "../../../renderer/text/text-layout.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkSamplingOptions.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skparagraph/include/ParagraphStyle.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <unordered_map>

namespace XOS::UI {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char16_t kNewline[] = u"\n";

using Common::Value;
using Detail::RichDeltaSpan;
using Detail::RichDeltaStyle;
using namespace skia::textlayout;

/**
 * @brief Identify a format addressed to the terminating newline.
 * @param format Requested formatting property.
 * @return True for paragraph-level formatting.
 */
bool IsLineFormat(RichFormat format) noexcept {
    return format >= RichFormat::ALIGN && format <= RichFormat::LIST;
}

/**
 * @brief Make a replacement style while preserving the source attachment.
 * @param source Previous style, or null for plain text.
 * @param name Attribute to replace, or empty to clear all attributes.
 * @param value Replacement value. Null or false removes the attribute.
 * @return Immutable style, or null for plain text.
 */
std::shared_ptr<const RichDeltaStyle>
MakeStyle(const RichDeltaStyle* source, std::string_view name = {}, const Value& value = {}) {
    Value::Object attributes;
    if (!name.empty()) {
        if (source && source->attributes_.GetObject()) {
            attributes = *source->attributes_.GetObject();
        }
        const auto* flag = value.GetScalar<bool>();
        if (value.IsNull() || (flag && !*flag)) {
            if (auto existing = attributes.entries_.find(name);
                existing != attributes.entries_.end()) {
                attributes.entries_.erase(existing);
            }
        } else {
            attributes.entries_.insert_or_assign(std::string(name), value);
        }
    }
    const Value embed = source ? source->embed_ : Value{};
    if (attributes.entries_.empty() && embed.IsNull()) {
        return {};
    }
    return std::make_shared<RichDeltaStyle>(Value(std::move(attributes)), embed);
}

/**
 * @brief Add a native embed's visible box using its logical dimensions.
 * @param builder Destination paragraph.
 * @param size Logical embed size.
 */
void AppendPlaceholder(ParagraphBuilder& builder, SkSize size) {
    builder.addPlaceholder(
        {size.width(),
         size.height(),
         PlaceholderAlignment::kAboveBaseline,
         TextBaseline::kAlphabetic,
         0});
}

}

/**
 * @brief Enable wrapping and the native multiline edit protocol.
 */
RichEditor::RichEditor() {
    static_cast<void>(SetMultiline(true));
}

/**
 * @brief Apply rich document properties alongside inherited appearance attributes.
 * @param name Attribute name.
 * @param value UTF-8 value.
 * @return True when the attribute was applied.
 */
bool RichEditor::SetAttribute(std::string_view name, std::string_view value) {
    if (name == RichStrings::kDelta) {
        return SetDelta(value);
    }
    if (name == RichStrings::kReadOnly) {
        const auto readOnly = Detail::ParseBoolean(value);
        if (readOnly) {
            SetReadOnly(*readOnly);
        }
        return readOnly.has_value();
    }
    if (name == RichStrings::kMultiline) {
        return Detail::ParseBoolean(value).value_or(false);
    }
    return TextField::SetAttribute(name, value);
}

/**
 * @brief Install a complete Delta with no partial changes on invalid input.
 * @param json Document Delta.
 * @return True when the text and styles were installed.
 */
bool RichEditor::SetDelta(std::string_view json) {
    auto document = RichDocument::ParseDelta(json);
    return document && SetDocument(std::move(*document));
}

/**
 * @brief Install a prepared document without parsing on the editor's UI thread.
 * @param document Owned native rich text and its presentation intervals.
 * @return True after replacing the document and resetting its undo history.
 */
bool RichEditor::SetDocument(RichDocument document) {
    if (!SetCommittedText(std::move(document.text_))) {
        return false;
    }
    spans_            = std::move(document.spans_);
    image_count_      = static_cast<std::size_t>(std::ranges::count_if(
        spans_, [](const auto& span) { return span.style_->run_.image_ != nullptr; }));
    line_style_count_ = static_cast<std::size_t>(std::ranges::count_if(
        spans_, [](const auto& span) { return span.style_->run_.line_ != RichLineStyle{}; }));
    InvalidateTextPresentation();
    return true;
}

/**
 * @brief Export the current committed document to its original interchange format.
 * @return Delta JSON consumable by RichText.
 */
std::string RichEditor::GetDelta() const {
    return Detail::WriteRichDelta(GetCommittedTextView(), spans_);
}

/**
 * @brief Export formatted content restricted to a specific UTF-16 interval.
 * @param first Inclusive fragment start.
 * @param count Length of the requested fragment.
 * @return Delta fragment or an empty string for an invalid source range.
 */
std::string RichEditor::GetDelta(std::size_t first, std::size_t count) const {
    const auto text = GetCommittedTextView();
    if (first > text.size() || count > text.size() - first ||
        !Detail::IsUtf16Boundary(text, first) || !Detail::IsUtf16Boundary(text, first + count)) {
        return {};
    }
    const auto spans = Detail::SliceRichStyles(spans_, first, first + count);
    return Detail::WriteRichDelta(text.substr(first, count), spans, false);
}

/**
 * @brief Apply validated incremental operations without resetting the document or its history.
 * @param json Relative change Delta.
 * @return True when the full change was applied.
 */
bool RichEditor::UpdateDelta(std::string_view json) {
    const auto edit = Detail::PlanRichDelta(json, GetCommittedTextView(), spans_);
    if (!edit) {
        return false;
    }
    const auto state  = QueryTextInputState(TextInputQuery::SUMMARY);
    const auto oldEnd = edit->first_ + edit->erased_;
    const auto newEnd = edit->first_ + edit->text_.size();
    const auto rebase = [&](std::size_t offset) {
        return offset < edit->first_ ? offset : newEnd + (std::max(offset, oldEnd) - oldEnd);
    };
    const auto selection = edit->erased_ == edit->text_.size()
                               ? std::pair(state.anchor_, state.caret_)
                               : std::pair(rebase(state.anchor_), rebase(state.caret_));
    return ApplyRichEdit(*edit, selection);
}

/**
 * @brief Replace a range with a styled fragment, preserving its attachment offsets.
 * @param first Inclusive UTF-16 start.
 * @param count Number of removed units.
 * @param json Insert-only Delta.
 * @return True after replacement.
 */
bool RichEditor::ReplaceWithDelta(std::size_t first, std::size_t count, std::string_view json) {
    const auto text = GetCommittedTextView();
    if (first > text.size() || count > text.size() - first) {
        return false;
    }
    Detail::RichDeltaEdit edit{.first_ = first, .erased_ = count};
    if (!Detail::ParseRichDelta(json, edit.text_, edit.spans_)) {
        return false;
    }
    for (auto& span : edit.spans_) {
        span.first_ += first;
        span.last_ += first;
    }
    return ApplyRichEdit(edit);
}

/**
 * @brief Insert one styled text span through normal undo and input notifications.
 * @param offset Committed UTF-16 offset.
 * @param text UTF-8 content.
 * @param attributes Optional inline formatting.
 * @return True after insertion.
 */
bool RichEditor::InsertText(std::size_t offset, std::string_view text, const Value& attributes) {
    const auto committed = GetCommittedTextView();
    if (offset > committed.size() || !Detail::IsUtf16Boundary(committed, offset) ||
        (!attributes.IsNull() && !attributes.GetObject())) {
        return false;
    }
    auto utf16 = Detail::ToUtf16(text);
    if (!text.empty() && utf16.empty()) {
        return false;
    }
    Detail::RichDeltaEdit edit{.first_ = offset, .text_ = std::move(utf16)};
    if (!edit.text_.empty() && attributes.GetObject() &&
        !attributes.GetObject()->entries_.empty()) {
        edit.spans_.push_back(
            {offset, offset + edit.text_.size(), std::make_shared<RichDeltaStyle>(attributes)});
    }
    return ApplyRichEdit(edit);
}

/**
 * @brief Remove UTF-16 units without disturbing the surviving document's styling.
 * @param first Inclusive committed offset.
 * @param count Number of units to erase.
 * @return True after deletion of the requested range.
 */
bool RichEditor::DeleteText(std::size_t first, std::size_t count) {
    const auto text = GetCommittedTextView();
    return first <= text.size() && count <= text.size() - first &&
           Detail::IsUtf16Boundary(text, first) && Detail::IsUtf16Boundary(text, first + count) &&
           ApplyRichEdit(Detail::RichDeltaEdit{.first_ = first, .erased_ = count});
}

/**
 * @brief Apply one inline attribute while keeping the current selection.
 * @param first Start in committed UTF-16 units.
 * @param count Number of units to format.
 * @param format Inline style.
 * @param value Replacement attribute.
 * @return True after applying the format.
 */
bool RichEditor::FormatText(
    std::size_t  first,
    std::size_t  count,
    RichFormat   format,
    const Value& value) {
    const auto text = GetCommittedTextView();
    const auto name = RichStrings::FormatKey(format);
    return !read_only_ && !name.empty() && !IsLineFormat(format) && first <= text.size() &&
           count <= text.size() - first && Detail::IsUtf16Boundary(text, first) &&
           Detail::IsUtf16Boundary(text, first + count) &&
           (count == 0 || ApplyInlineFormat(first, first + count, name, value));
}

/**
 * @brief Install one rich splice while preserving unaffected shape and history indexes.
 * @param edit Prepared replacement with absolute style positions.
 * @param selection Optional directional selection following the change.
 * @return True when the native editor accepted the transaction.
 */
bool RichEditor::ApplyRichEdit(
    const Detail::RichDeltaEdit&                       edit,
    std::optional<std::pair<std::size_t, std::size_t>> selection) {
    if (edit.erased_ == 0 && edit.text_.empty()) {
        return true;
    }
    const bool textChanged = GetCommittedTextView().substr(edit.first_, edit.erased_) != edit.text_;
    if (!ApplyDocumentEdit(
            edit.first_,
            edit.erased_,
            edit.text_,
            [&] {
                try {
                    SpliceStyles(edit.first_, edit.text_.size(), edit.text_.size(), edit.spans_);
                    typing_offset_.reset();
                } catch (const std::bad_alloc&) {
                    /*
                     * Retain the committed text without exposing stale formatting offsets.
                     */
                    OnCommittedTextReset();
                }
            },
            selection)) {
        return false;
    }
    if (!textChanged) {
        OnEditorTextChanged(edit.first_, edit.erased_, edit.text_.size());
    }
    EmitFormatChanged();
    return true;
}

/**
 * @brief Report shared inline attributes, omitting mixed or unformatted values.
 * @return Common formatting attributes for the selection or next typed text.
 */
Value RichEditor::GetFormats() const {
    const auto [first, last] = GetSelection();
    const auto initial =
        first == last && typing_offset_ == first
            ? typing_style_
            : StyleAt(first == last && first > 0 ? first - 1 : first, std::max(first + 1, last))
                  .first;
    if (!initial || !initial->attributes_.GetObject()) {
        return {};
    }
    Value::Object result = *initial->attributes_.GetObject();
    for (auto position = first; position < last && !result.entries_.empty();) {
        const auto [style, end] = StyleAt(position, last);
        if (!style) {
            return {};
        }
        if (style != initial) {
            std::erase_if(result.entries_, [&](const auto& entry) {
                const auto* other = style->attributes_.Find(entry.first);
                if (!other) {
                    return true;
                }
                const auto a = Common::WriteJson(entry.second);
                const auto b = Common::WriteJson(*other);
                return !a || !b || a.GetValue() != b.GetValue();
            });
        }
        position = end;
    }
    return Value(std::move(result));
}

/**
 * @brief Read selection offsets without copying the document or shaping text.
 * @return Ascending committed UTF-16 positions.
 */
std::pair<std::size_t, std::size_t> RichEditor::GetSelection() const {
    const auto state = QueryTextInputState(TextInputQuery::SUMMARY);
    return std::minmax(state.anchor_, state.caret_);
}

/**
 * @brief Look up a style and the end of its interval or of an unformatted gap.
 * @param position Committed UTF-16 position.
 * @param limit Maximum returned end.
 * @return Shared style and next boundary.
 */
std::pair<std::shared_ptr<const RichDeltaStyle>, std::size_t> RichEditor::StyleAt(
    std::size_t position,
    std::size_t limit) const {
    const auto span = std::ranges::upper_bound(spans_, position, {}, &RichDeltaSpan::last_);
    if (span == spans_.end()) {
        return {{}, limit};
    }
    if (position < span->first_) {
        return {{}, std::min(limit, span->first_)};
    }
    return {span->style_, std::min(limit, span->last_)};
}

/**
 * @brief Translate displayed ranges to committed formatting around the editable preedit.
 * @param position Displayed UTF-16 offset.
 * @param limit End of the displayed block.
 * @param state Native composing state.
 * @return Shared style and next display boundary.
 */
std::pair<std::shared_ptr<const RichDeltaStyle>, std::size_t> RichEditor::DisplayStyleAt(
    std::size_t           position,
    std::size_t           limit,
    const TextInputState& state) const {
    if (!state.marked_replacement_) {
        return StyleAt(position, limit);
    }
    const auto [first, last] = *state.marked_replacement_;
    const auto end           = first + state.marked_length_;
    if (position < first) {
        return StyleAt(position, std::min(limit, first));
    }
    if (position < end) {
        auto style = typing_offset_ == first ? typing_style_
                     : first == 0            ? nullptr
                                             : StyleAt(first - 1, first).first;
        if (style && !style->embed_.IsNull()) {
            style.reset();
        }
        return {std::move(style), std::min(limit, end)};
    }
    auto [style, next] = StyleAt(last + (position - end), last + (limit - end));
    return {std::move(style), end + (next - last)};
}

/**
 * @brief Replace the affected formatting intervals and rebase the trailing ranges.
 * @param first Old interval start.
 * @param erased Old length.
 * @param inserted New length.
 * @param replacement New formatting in absolute document offsets.
 */
void RichEditor::SpliceStyles(
    std::size_t                    first,
    std::size_t                    erased,
    std::size_t                    inserted,
    std::span<const RichDeltaSpan> replacement) {
    const auto end     = first + erased;
    const auto after   = first + inserted;
    const auto beginIt = std::ranges::upper_bound(spans_, first, {}, &RichDeltaSpan::last_);
    const auto endIt =
        std::ranges::lower_bound(beginIt, spans_.end(), end, {}, &RichDeltaSpan::first_);
    const auto begin = static_cast<std::size_t>(beginIt - spans_.begin());
    const auto limit = static_cast<std::size_t>(endIt - spans_.begin());

    const bool                 hasLeft  = beginIt != spans_.end() && beginIt->first_ < first;
    const bool                 hasRight = endIt != beginIt && std::prev(endIt)->last_ > end;
    std::vector<RichDeltaSpan> fragments;
    fragments.reserve(replacement.size() + hasLeft + hasRight);
    if (hasLeft) {
        fragments.push_back({beginIt->first_, first, beginIt->style_});
    }
    for (const auto& span : replacement) {
        if (!fragments.empty() && fragments.back().last_ == span.first_ &&
            fragments.back().style_ == span.style_ && span.style_->embed_.IsNull()) {
            fragments.back().last_ = span.last_;
        } else {
            fragments.push_back(span);
        }
    }
    if (hasRight) {
        const auto& tail = *std::prev(endIt);
        if (!fragments.empty() && fragments.back().last_ == after &&
            fragments.back().style_ == tail.style_ && tail.style_->embed_.IsNull()) {
            fragments.back().last_ = after + (tail.last_ - end);
        } else {
            fragments.push_back({after, after + (tail.last_ - end), tail.style_});
        }
    }
    const auto size = spans_.size() - (limit - begin) + fragments.size();
    if (size > spans_.capacity()) {
        spans_.reserve(std::max(size, spans_.capacity() * 2));
    }
    const auto isImage = [](const RichDeltaSpan& span) {
        return span.style_->run_.image_ != nullptr;
    };
    image_count_ -= static_cast<std::size_t>(
        std::count_if(spans_.begin() + begin, spans_.begin() + limit, isImage));
    image_count_ += static_cast<std::size_t>(std::ranges::count_if(fragments, isImage));
    const auto isLineStyle = [](const RichDeltaSpan& span) {
        return span.style_->run_.line_ != RichLineStyle{};
    };
    line_style_count_ -= static_cast<std::size_t>(
        std::count_if(spans_.begin() + begin, spans_.begin() + limit, isLineStyle));
    line_style_count_ += static_cast<std::size_t>(std::ranges::count_if(fragments, isLineStyle));
    ++formatting_generation_;
    if (erased != inserted) {
        for (auto span = spans_.begin() + limit; span != spans_.end(); ++span) {
            span->first_ = after + (span->first_ - end);
            span->last_  = after + (span->last_ - end);
        }
    }
    if (limit - begin == fragments.size()) {
        std::move(fragments.begin(), fragments.end(), spans_.begin() + begin);
    } else {
        const auto at = spans_.erase(spans_.begin() + begin, spans_.begin() + limit);
        spans_.insert(
            at,
            std::make_move_iterator(fragments.begin()),
            std::make_move_iterator(fragments.end()));
    }
}

/**
 * @brief Snapshot only the formatting intersecting the inverse transaction.
 * @param first Start of the affected range.
 * @param count UTF-16 units affected.
 * @return Restorer used by the native undo and redo stacks.
 */
std::function<void()> RichEditor::CaptureEditPresentation(std::size_t first, std::size_t count) {
    std::vector<RichDeltaSpan> previous;
    const auto                 end = first + count;
    if (count != 0) {
        auto span = std::ranges::upper_bound(spans_, first, {}, &RichDeltaSpan::last_);
        for (; span != spans_.end() && span->first_ < end; ++span) {
            previous.push_back(
                {std::max(first, span->first_), std::min(end, span->last_), span->style_});
        }
    }
    return [this, first, count, previous = std::move(previous)] {
        if (count != 0) {
            SpliceStyles(first, count, count, previous);
        }
        typing_offset_.reset();
    };
}

/**
 * @brief Inherit the insertion style and synchronize text and style offsets.
 * @param offset Start of the text edit.
 * @param erased Removed units.
 * @param inserted Newly inserted units.
 * @param revision Committed text revision.
 */
void RichEditor::OnCommittedTextSpliced(
    std::size_t   offset,
    std::size_t   erased,
    std::size_t   inserted,
    std::uint64_t revision) noexcept {
    static_cast<void>(revision);
    auto style = std::exchange(pending_embed_, {});
    if (!style && inserted != 0) {
        if (typing_offset_ == offset) {
            style = typing_style_;
        } else if (offset != 0) {
            style = StyleAt(offset - 1, offset).first;
        } else if (erased != 0) {
            style = StyleAt(offset, offset + erased).first;
        }
        if (style && !style->embed_.IsNull()) {
            style.reset();
        }
    }
    try {
        if (style && inserted != 0) {
            const RichDeltaSpan span{offset, offset + inserted, std::move(style)};
            SpliceStyles(offset, erased, inserted, std::span(&span, 1));
        } else if (!spans_.empty()) {
            SpliceStyles(offset, erased, inserted, {});
        }
    } catch (const std::bad_alloc&) {
        /*
         * The base document already committed. Discard stale offsets before paint or export.
         */
        spans_.clear();
        image_count_      = 0;
        line_style_count_ = 0;
        ++formatting_generation_;
    }
    if (typing_offset_ == offset) {
        typing_offset_ = offset + inserted;
    } else {
        typing_offset_.reset();
    }
}

/**
 * @brief Discard style and typing metadata for a replacement document.
 */
void RichEditor::OnCommittedTextReset() noexcept {
    spans_.clear();
    image_count_      = 0;
    line_style_count_ = 0;
    ++formatting_generation_;
    typing_style_.reset();
    typing_offset_.reset();
}

/**
 * @brief Apply a named formatting attribute to the selection or pending typing.
 * @param format Delta attribute.
 * @param value New attribute value.
 * @return True for an accepted formatting request.
 */
bool RichEditor::Format(RichFormat format, const Value& value) {
    if (IsLineFormat(format)) {
        const auto [first, last] = GetSelection();
        return FormatLine(first, last - first, format, value);
    }
    const auto name = RichStrings::FormatKey(format);
    return !name.empty() && ApplyFormat(name, value);
}

/**
 * @brief Apply the selection's font size as numeric Delta formatting.
 * @param size New logical font size, or empty for inherited sizing.
 * @return True when the selection was updated.
 */
bool RichEditor::SetSelectionFontSize(std::optional<float> size) {
    return (!size || (std::isfinite(*size) && *size > 0 && *size <= 512)) &&
           Format(RichFormat::SIZE, size ? Value(static_cast<double>(*size)) : Value{});
}

/**
 * @brief Apply a paragraph format by patching only the selected lines' terminators.
 * @param first Start of the scoped range.
 * @param count Number of selected UTF-16 units, or zero for the current line.
 * @param format Paragraph formatting attribute.
 * @param value New setting, or null to remove it.
 * @return True when the native transaction was committed.
 */
bool RichEditor::FormatLine(
    std::size_t  first,
    std::size_t  count,
    RichFormat   format,
    const Value& value) {
    const auto text = GetCommittedTextView();
    if (read_only_ || !IsLineFormat(format) || first > text.size() || count > text.size() - first) {
        return false;
    }
    const auto            limit = first + count;
    const auto            name  = RichStrings::FormatKey(format);
    Detail::RichDeltaEdit edit{.first_ = std::min(text.find(u'\n', first), text.size())};
    auto                  cursor = edit.first_;
    for (;;) {
        const auto end = std::min(text.find(u'\n', cursor), text.size());
        for (auto span : Detail::SliceRichStyles(spans_, cursor, end)) {
            span.first_ += cursor;
            span.last_ += cursor;
            edit.spans_.push_back(std::move(span));
        }
        edit.text_.append(text.substr(cursor, end - cursor));
        if (end < text.size() || !value.IsNull()) {
            edit.text_.push_back(u'\n');
            const auto previous = end < text.size() ? StyleAt(end, end + 1).first : nullptr;
            if (auto style = MakeStyle(previous.get(), name, value)) {
                edit.spans_.push_back({end, end + 1, std::move(style)});
            }
        }
        cursor = end + (end < text.size());
        if (cursor >= limit || end == text.size()) {
            break;
        }
    }
    edit.erased_     = cursor - edit.first_;
    const auto state = QueryTextInputState(TextInputQuery::SUMMARY);
    return ApplyRichEdit(edit, std::pair(state.anchor_, state.caret_));
}

/**
 * @brief Select the per-hard-line layout when paragraph styling is present.
 * @return True when at least one indexed span carries paragraph properties.
 */
bool RichEditor::UsesHardLineLayout() const noexcept {
    return line_style_count_ != 0;
}

/**
 * @brief Find the Delta attributes on the newline after this paragraph.
 * @param source Committed UTF-16 paragraph start.
 * @return Borrowed document style by shared ownership.
 */
std::shared_ptr<const RichDeltaStyle> RichEditor::FindLineStyle(std::size_t source) const {
    const auto end = GetCommittedTextView().find(u'\n', source);
    if (end == std::u16string_view::npos) {
        return {};
    }
    auto style = StyleAt(end, end + 1).first;
    return style && style->run_.line_ != RichLineStyle{} ? std::move(style) : nullptr;
}

/**
 * @brief Set the native layout parameters for an independently shaped hard line.
 * @param style Mutable Skia paragraph style.
 * @param source Logical start of the corresponding committed line.
 * @return Leading indentation.
 */
float RichEditor::ConfigureEditorParagraph(ParagraphStyle& style, std::size_t source) const {
    const auto line = FindLineStyle(source);
    return line ? Detail::ApplyRichLineStyle(style, line->run_.line_) : 0;
}

/**
 * @brief Number a contiguous list in document order, with a cached viewport lookup.
 * @param source Logical start of the requested paragraph.
 * @return One-based list item index.
 */
std::size_t RichEditor::GetListOrdinal(std::size_t source) const {
    if (ordered_generation_ != formatting_generation_) {
        ordered_lines_.clear();
        const auto  text   = GetCommittedTextView();
        std::size_t number = 0;
        for (std::size_t first = 0;;) {
            const auto end = text.find(u'\n', first);
            if (end == std::u16string_view::npos) {
                break;
            }
            const auto style = StyleAt(end, end + 1).first;
            if (style && style->run_.line_.list_ == RichListMarker::ORDERED) {
                ordered_lines_.emplace_back(first, ++number);
            } else {
                number = 0;
            }
            first = end + 1;
        }
        ordered_generation_ = formatting_generation_;
    }
    const auto item = std::ranges::lower_bound(
        ordered_lines_, source, {}, &std::pair<std::size_t, std::size_t>::first);
    return item != ordered_lines_.end() && item->first == source ? item->second : 1;
}

/**
 * @brief Apply one undoable formatting transaction.
 * @param name Attribute to modify, or empty to remove formatting.
 * @param value New attribute value.
 * @return True when the formatting was applied.
 */
bool RichEditor::ApplyFormat(std::string_view name, const Value& value) {
    if (read_only_) {
        return false;
    }

    /*
     * Complete preedit before applying attributes to committed offsets.
     */
    static_cast<void>(TextField::OnTextInput({.type_ = TextInputEvent::Type::CONFIRM_MARKED}));
    const auto [first, last] = GetSelection();
    if (first == last) {
        auto style = typing_offset_ == first ? typing_style_
                     : first != 0            ? StyleAt(first - 1, first).first
                                             : nullptr;
        typing_style_ =
            MakeStyle(style && style->embed_.IsNull() ? style.get() : nullptr, name, value);
        typing_offset_ = first;
        ++formatting_generation_;
        EmitFormatChanged();
        return true;
    }
    return ApplyInlineFormat(first, last, name, value);
}

/**
 * @brief Update the chosen style on a validated, nonempty document range.
 * @param first Inclusive UTF-16 start.
 * @param last Exclusive UTF-16 end.
 * @param name Attribute name or empty to clear styling.
 * @param value New attribute value.
 * @return True after publishing the formatting transaction.
 */
bool RichEditor::ApplyInlineFormat(
    std::size_t      first,
    std::size_t      last,
    std::string_view name,
    const Value&     value) {
    std::vector<RichDeltaSpan>                                                       replacement;
    std::unordered_map<const RichDeltaStyle*, std::shared_ptr<const RichDeltaStyle>> formatted;
    for (auto position = first; position < last;) {
        const auto [style, next] = StyleAt(position, last);
        const auto [it, fresh]   = formatted.try_emplace(style.get());
        if (fresh) {
            it->second = MakeStyle(style.get(), name, value);
        }
        if (it->second) {
            replacement.push_back({position, next, it->second});
        }
        position = next;
    }
    RecordPresentationEdit(first, last - first);
    SpliceStyles(first, last - first, last - first, replacement);
    typing_offset_.reset();
    InvalidateTextPresentation(first);
    OnEditorTextChanged(first, last - first, last - first);
    EmitFormatChanged();
    return true;
}

/**
 * @brief Clear attributes while retaining text and embedded objects.
 * @return True when the formatting command was accepted.
 */
bool RichEditor::RemoveFormat() {
    return ApplyFormat({}, {});
}

/**
 * @brief Insert an attachment through the native editing and undo path.
 * @param object A single-key Delta embed.
 * @return True after the text engine commits its replacement character.
 */
bool RichEditor::InsertEmbed(const Value& object) {
    if (read_only_ || !object.GetObject() || object.GetObject()->entries_.size() != 1) {
        return false;
    }
    const auto first = GetSelection().first;
    pending_embed_   = std::make_shared<RichDeltaStyle>(Value{}, object);
    TextInputEvent event{
        .type_              = TextInputEvent::Type::REPLACE,
        .text_              = RichStrings::kObjectReplacement,
        .replacement_       = std::pair(first, first),
        .exact_replacement_ = true,
    };
    static_cast<void>(TextField::OnTextInput(event));
    return !std::exchange(pending_embed_, {});
}

/**
 * @brief Insert a self-contained raster image using the typed attachment API.
 * @param dataUrl Encoded image data.
 * @return True when a raster image was inserted.
 */
bool RichEditor::InsertImage(std::string_view dataUrl) {
    if (!dataUrl.starts_with(RichStrings::kRasterDataPrefix)) {
        return false;
    }
    Value::Object image;
    image.entries_.emplace(RichStrings::kImageEmbed, Value(std::string(dataUrl)));
    return InsertEmbed(Value(std::move(image)));
}

/**
 * @brief Toggle interactive edit and composition permissions.
 * @param readOnly Whether mutations are disabled.
 */
void RichEditor::SetReadOnly(bool readOnly) noexcept {
    if (readOnly && !read_only_) {
        static_cast<void>(TextField::OnTextInput({.type_ = TextInputEvent::Type::UNMARK}));
    }
    read_only_ = readOnly;
    SetVisualState(ElementState::READ_ONLY, readOnly);
}

/**
 * @brief Toggle common inline styles for a platform-provided shortcut.
 * @param event Physical keyboard event.
 * @return True when the shortcut was handled.
 */
bool RichEditor::OnKeyInput(const KeyEvent& event) {
    if (!event.pressed_ || !(event.control_ || event.super_) || event.alt_ || event.shift_) {
        return TextField::OnKeyInput(event);
    }
    switch (event.symbol_) {
    case 'b':
    case 'B': return ToggleFormat(RichFormat::BOLD);
    case 'i':
    case 'I': return ToggleFormat(RichFormat::ITALIC);
    case 'u':
    case 'U': return ToggleFormat(RichFormat::UNDERLINE);
    default:  return TextField::OnKeyInput(event);
    }
}

/**
 * @brief Toggle a boolean style using the first selected character or current typing style.
 * @param name Boolean attribute name.
 * @param format Format.
 * @return True when the command was applied.
 */
bool RichEditor::ToggleFormat(RichFormat format) {
    const auto name          = RichStrings::FormatKey(format);
    const auto [first, last] = GetSelection();
    const auto  offset       = first == last && first != 0 ? first - 1 : first;
    const auto  style        = IsLineFormat(format) ? FindLineStyle(first)
                               : first == last && typing_offset_ == first
                                   ? typing_style_
                                   : StyleAt(offset, offset + 1).first;
    const auto* previous     = style ? style->attributes_.FindScalar<bool>(name) : nullptr;
    return Format(format, Value(!previous || !*previous));
}

/**
 * @brief Report whether editing commands are disabled.
 * @return True in read-only mode.
 */
bool RichEditor::IsReadOnly() const noexcept {
    return read_only_;
}

/**
 * @brief Retrieve a URL without opening it or assigning a navigation policy.
 * @param offset UTF-16 position of the linked character.
 * @return Link destination when set.
 */
std::optional<std::string> RichEditor::GetLink(std::size_t offset) const {
    if (offset >= GetCommittedTextView().size()) {
        return {};
    }
    const auto  style = StyleAt(offset, offset + 1).first;
    const auto* link =
        style ? style->attributes_.FindScalar<std::string>(RichStrings::kLink) : nullptr;
    return link && !link->empty() ? std::optional(*link) : std::nullopt;
}

/**
 * @brief Report changed UTF-16 ranges through the component's selection event.
 */
void RichEditor::OnEditorSelectionChanged() {
    const auto selection = GetSelection();
    if (selection == std::exchange(reported_selection_, selection) ||
        !HasEventSubscriber(RichStrings::kSelectionChanged)) {
        return;
    }
    Value::Object range;
    range.entries_.emplace(RichStrings::kIndex, Value(static_cast<std::int64_t>(selection.first)));
    range.entries_.emplace(
        RichStrings::kLength, Value(static_cast<std::int64_t>(selection.second - selection.first)));
    if (const auto json = Common::WriteJson(Value(std::move(range)))) {
        static_cast<void>(EmitEvent(RichStrings::kSelectionChanged, json.GetValue()));
    }
}

/**
 * @brief Serialize just the committed splice for subscribers of the compact change event.
 * @param first Start of the modified range.
 * @param erased Original length.
 * @param inserted Replacement length.
 */
void RichEditor::OnEditorTextChanged(std::size_t first, std::size_t erased, std::size_t inserted) {
    if (!HasEventSubscriber(RichStrings::kDeltaChanged)) {
        return;
    }
    const auto fragment = Common::ParseJson(GetDelta(first, inserted));
    if (!fragment) {
        return;
    }
    auto       operations = Value::Array{};
    const auto append     = [&](std::string_view key, std::size_t count) {
        if (count != 0) {
            Value::Object op;
            op.entries_.emplace(key, Value(static_cast<std::int64_t>(count)));
            operations.emplace_back(std::move(op));
        }
    };
    append(RichStrings::kRetain, first);
    append(RichStrings::kDelete, erased);
    const auto* insertedOps = fragment.GetValue().Find(RichStrings::kOps);
    if (insertedOps && insertedOps->GetArray()) {
        const auto& source = *insertedOps->GetArray();
        operations.insert(operations.end(), source.begin(), source.end());
    }
    Value::Object change;
    change.entries_.emplace(RichStrings::kOps, Value(std::move(operations)));
    if (const auto json = Common::WriteJson(Value(std::move(change)))) {
        static_cast<void>(EmitEvent(RichStrings::kDeltaChanged, json.GetValue()));
    }
}

/**
 * @brief Forward editing commands and platform IME input subject to the read-only mode.
 * @param event Native UTF-16 editing event.
 * @return True when the editor handled or blocked the event.
 */
bool RichEditor::OnTextInput(const TextInputEvent& event) {
    if (!read_only_) {
        if (UsesHardLineLayout() && event.type_ == TextInputEvent::Type::COMMAND &&
            event.command_ == TextCommand::ENTER && !HasMarkedText()) {
            const auto [first, last] = GetSelection();
            if (const auto line = FindLineStyle(first)) {
                Detail::RichDeltaEdit edit{
                    .first_  = first,
                    .erased_ = last - first,
                    .text_   = kNewline,
                    .spans_  = {{first, first + 1, line}},
                };
                return ApplyRichEdit(edit);
            }
        }
        return TextField::OnTextInput(event);
    }
    if (event.type_ != TextInputEvent::Type::COMMAND) {
        return true;
    }
    switch (event.command_) {
    case TextCommand::BACKSPACE:
    case TextCommand::DELETE_FORWARD:
    case TextCommand::DELETE_WORD_BACKWARD:
    case TextCommand::DELETE_WORD_FORWARD:
    case TextCommand::ENTER:
    case TextCommand::CUT:
    case TextCommand::PASTE:
    case TextCommand::UNDO:
    case TextCommand::REDO:                 return true;
    default:                                return TextField::OnTextInput(event);
    }
}

/**
 * @brief Key a shaped block by its exact relative formatting and embed identities.
 * @param source Offset in the indexed source, unused by rich text.
 * @param first Start in the display text.
 * @param last Exclusive end in the display text.
 * @return Borrowed shape cache key, independent of changes outside this block.
 */
std::u16string_view
RichEditor::GetEditorShapeContext(std::size_t source, std::size_t first, std::size_t last) const {
    const auto state  = QueryTextInputState(TextInputQuery::SUMMARY);
    const auto marked = state.marked_replacement_.value_or(std::pair<std::size_t, std::size_t>{});
    const auto line   = UsesHardLineLayout() ? FindLineStyle(source) : nullptr;
    const std::array<std::uint64_t, 7> context = {
        first,
        last,
        formatting_generation_,
        marked.first,
        marked.second,
        state.marked_length_,
        line ? line->identity_ : 0};
    if (context == key_context_) {
        return cache_key_;
    }
    cache_key_.clear();
    const auto append = [this](std::uint64_t value) {
        for (std::size_t word = 0; word < 4; ++word) {
            cache_key_.push_back(static_cast<char16_t>(value >> (word * 16)));
        }
    };
    if (line) {
        append(line->identity_);
    }
    for (auto position = first; position < last;) {
        const auto [style, end] = DisplayStyleAt(position, last, state);
        if (style) {
            append(position - first);
            append(end - first);
            append(style->identity_);
        }
        position = end;
    }
    key_context_ = context;
    return cache_key_;
}

/**
 * @brief Append formatted runs and image positions to a Skia paragraph on demand.
 * @param builder Destination paragraph.
 * @param text Current block's display text.
 * @param defaults Theme typography.
 * @param context Borrowed cache key.
 * @param first Start of the block in the display document.
 */
void RichEditor::AppendEditorText(
    ParagraphBuilder&     builder,
    const std::u16string& text,
    const TextStyle&      defaults,
    std::u16string_view   context,
    std::size_t           first) const {
    static_cast<void>(context);
    const auto state = QueryTextInputState(TextInputQuery::SUMMARY);
    if (state.text_length_ == 0 && state.marked_length_ == 0) {
        builder.addText(text);
        return;
    }
    const auto last = first + text.size();
    for (auto position = first; position < last;) {
        const auto [style, next] = DisplayStyleAt(position, last, state);
        if (style && style->run_.image_) {
            AppendPlaceholder(builder, style->run_.image_size_);
        } else {
            if (style) {
                builder.pushStyle(Detail::MakeRichSpanStyle(style->run_, defaults));
            }
            builder.addText(text.substr(position - first, next - position));
            if (style) {
                builder.pop();
            }
        }
        position = next;
    }
}

/**
 * @brief Draw image attachments intersecting the current block's viewport.
 * @param canvas Clipped paint canvas.
 * @param paragraph Shaped paragraph for geometry lookups.
 * @param first Start of the block in displayed text.
 * @param last End of the block in displayed text.
 * @param origin Paragraph origin in logical pixels.
 */
void RichEditor::PaintEditorAttachments(
    SkCanvas&   canvas,
    Paragraph&  paragraph,
    std::size_t first,
    std::size_t last,
    SkPoint     origin) {
    if (image_count_ == 0 && !UsesHardLineLayout()) {
        return;
    }
    const auto state = QueryTextInputState(TextInputQuery::SUMMARY);
    if (UsesHardLineLayout()) {
        auto source = first;
        if (state.marked_replacement_) {
            const auto [start, end] = *state.marked_replacement_;
            const auto displayEnd   = start + state.marked_length_;
            if (source >= displayEnd) {
                source = end + source - displayEnd;
            }
        }
        if (const auto line = FindLineStyle(source)) {
            const auto& format = line->run_.line_;
            const auto  ordinal =
                format.list_ == RichListMarker::ORDERED ? GetListOrdinal(source) : 0;
            Detail::PaintRichLineMarker(
                canvas,
                format,
                paragraph,
                origin,
                ordinal,
                format.rtl_ || GetWritingDirection() == YGDirectionRTL);
        }
    }
    if (image_count_ == 0 || first == last) {
        return;
    }
    const auto clip         = canvas.getLocalClipBounds();
    const auto [begin, end] = Detail::GetVisibleSelectionRange(
        paragraph, 0, last - first, clip.top() - origin.y(), clip.bottom() - origin.y());
    for (auto position = first + begin; position < first + end;) {
        const auto [style, next] = DisplayStyleAt(position, first + end, state);
        if (style && style->run_.image_) {
            const auto boxes = paragraph.getRectsForRange(
                position - first,
                position - first + 1,
                RectHeightStyle::kTight,
                RectWidthStyle::kTight);
            if (!boxes.empty()) {
                canvas.drawImageRect(
                    style->run_.image_,
                    boxes.front().rect.makeOffset(origin.x(), origin.y()),
                    SkSamplingOptions());
            }
        }
        position = next;
    }
}

/**
 * @brief Publish an edit without eagerly serializing the document.
 */
void RichEditor::EmitFormatChanged() {
    static_cast<void>(EmitEvent(RichStrings::kFormatChanged));
}

}
