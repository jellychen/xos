/**
 * @file rich-text.cc
 * @brief Shapes read-only rich text and handles selection over text and inline images.
 */

#include "rich-text.h"
#include "rich-text-layout-request.h"

#include "rich-delta.h"
#include "rich-strings.h"

#include "../../attr/attributes.h"
#include "../../../backend/unicode.h"
#include "../../../renderer/text/text-layout.h"
#if !defined(XOS_UI_DISABLE_VIEW_MENU_WINDOW)
#include "../../x/menu-window.h"
#endif

#include "include/core/SkCanvas.h"
#include "modules/skparagraph/include/ParagraphStyle.h"
#include "modules/skunicode/include/SkUnicode.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <iterator>
#include <utility>

namespace XOS::UI {
namespace {

using namespace skia::textlayout;

/**
 * @brief Fill unspecified image dimensions from the intrinsic aspect ratio.
 * @param run Image run to normalize before layout.
 * @return True if the resulting size can be represented in logical pixels.
 */
bool ResolveImageSize(RichTextRun& run) {
    auto width  = run.image_size_.width();
    auto height = run.image_size_.height();
    if (!std::isfinite(width) || !std::isfinite(height) || width < 0 || height < 0) {
        return false;
    }
    const auto intrinsicWidth  = static_cast<float>(run.image_->width());
    const auto intrinsicHeight = static_cast<float>(run.image_->height());
    if (width == 0 && height == 0) {
        width  = intrinsicWidth;
        height = intrinsicHeight;
    } else if (width == 0) {
        width = (intrinsicWidth / intrinsicHeight) * height;
    } else if (height == 0) {
        height = (intrinsicHeight / intrinsicWidth) * width;
    }
    run.image_size_ = SkSize::Make(width, height);
    return width > 0 && height > 0 && std::isfinite(width) && std::isfinite(height);
}

/**
 * @brief Measure a run's serialized layout length in UTF-8 bytes.
 * @param run Text or inline image.
 * @return Bytes including the three-byte placeholder of an image.
 */
std::size_t RunBytes(const RichTextRun& run) noexcept {
    return run.image_ ? 3 : run.text_.size();
}

/**
 * @brief Check a run's byte budget and normalize its layout inputs.
 * @param run Source span being installed.
 * @param bytes Total layout bytes used so far, updated on success.
 * @return True when this run has valid dimensions and fits the document budget.
 */
bool ValidateRun(RichTextRun& run, std::size_t& bytes) {
    const auto length = RunBytes(run);
    if (length > INT_MAX - bytes || run.text_.size() > INT_MAX ||
        (run.font_size_ && (!std::isfinite(*run.font_size_) || *run.font_size_ <= 0)) ||
        !std::isfinite(run.line_.spacing_after_) || run.line_.spacing_after_ < 0 ||
        run.line_.heading_ > 6 || (run.image_ && !ResolveImageSize(run))) {
        return false;
    }
    bytes += length;
    return true;
}

/**
 * @brief Reserve growth before a transaction mutates any parallel indexes.
 * @tparam Storage Contiguous string or vector storage.
 * @param storage Container that will be changed.
 * @param required Size after the planned mutation.
 */
template <class Storage>
void ReserveForEdit(Storage& storage, std::size_t required) {
    if (required > storage.capacity()) {
        const auto spare = std::min(storage.capacity(), storage.max_size() - storage.capacity());
        storage.reserve(std::max(required, storage.capacity() + spare));
    }
}

}

/**
 * @brief Register intrinsic Yoga measurement without continuous frame callbacks.
 */
RichText::RichText() : Element(true, false), alignment_(TextAlign::kStart) {
}

/**
 * @brief Release selection data and the retained paragraph.
 */
RichText::~RichText() = default;

/**
 * @brief Apply document defaults and standard element properties.
 * @param name Declarative property.
 * @param value UTF-8 attribute value.
 * @return True when a valid value was applied.
 */
bool RichText::SetAttribute(std::string_view name, std::string_view value) {
    if (name == RichStrings::kDelta) {
        return SetDelta(value);
    }
    if (name == RichStrings::kText) {
        return SetRuns({{.text_ = std::string(value)}});
    }
    if (name == RichStrings::kSelectable) {
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        SetSelectable(*enabled);
        return true;
    }
    if (name == RichStrings::kTextAlign) {
        constexpr std::pair<std::string_view, TextAlign> alignments[]{
            {  RichStrings::kStart,   TextAlign::kStart},
            {    RichStrings::kEnd,     TextAlign::kEnd},
            {   RichStrings::kLeft,    TextAlign::kLeft},
            {  RichStrings::kRight,   TextAlign::kRight},
            { RichStrings::kCenter,  TextAlign::kCenter},
            {RichStrings::kJustify, TextAlign::kJustify}
        };
        const auto found = std::ranges::find_if(
            alignments, [value](const auto& entry) { return entry.first == value; });
        if (found == std::end(alignments)) {
            return false;
        }
        alignment_ = found->second;
    } else if (name == RichStrings::kFontSize) {
        const auto size = Detail::ParseNumber(value);
        return size && SetFontSize(*size);
    } else if (name == RichStrings::kSelectionColor || name == RichStrings::kTextColor) {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        if (name == RichStrings::kSelectionColor) {
            selection_color_ = *color;
            Invalidate();
            return true;
        }
        text_color_ = *color;
    } else {
        bool       changed = false;
        const auto handled = Detail::SetTextAppearance(appearance_, name, value, &changed);
        if (!handled) {
            return Element::SetAttribute(name, value);
        }
        if (!*handled || !changed) {
            return *handled;
        }
    }
    ResetLayout();
    return true;
}

/**
 * @brief Set the default font size inherited by plain display runs.
 * @param size Logical pixel size of the font.
 * @return True when the size can be applied.
 */
bool RichText::SetFontSize(float size) noexcept {
    if (!std::isfinite(size) || size <= 0) {
        return false;
    }
    if (font_size_ != size) {
        font_size_ = size;
        ResetLayout();
    }
    return true;
}

/**
 * @brief Decode a document with the same style projection as the rich editor.
 * @param json Document Delta.
 * @return True after installing matching Skia runs.
 */
bool RichText::SetDelta(std::string_view json) {
    auto document = RichDocument::ParseDelta(json);
    return document && SetDocument(std::move(*document));
}

/**
 * @brief Install the same prepared document type consumed by RichEditor.
 * @param document Owned native rich text and attachments.
 * @return True after installing its display runs.
 */
bool RichText::SetDocument(RichDocument document) {
    return SetRuns(Detail::MakeRichTextRuns(document.text_, document.spans_));
}

/**
 * @brief Validate and install the source runs as a single logical selection space.
 * @param runs Owned material to shape in document order.
 * @return True when the new document was installed.
 */
bool RichText::SetRuns(std::vector<RichTextRun> runs) {
    return InstallRuns(std::move(runs), {});
}

/**
 * @brief Install validated runs and use matching worker shaping when available.
 * @param runs Owned styled content.
 * @param prepared Optional ready shape for these exact runs.
 * @param preserveSelection Keep the caret and selection when the Unicode text is unchanged.
 * @return True when installed.
 */
bool RichText::InstallRuns(
    std::vector<RichTextRun>                runs,
    std::unique_ptr<Detail::RichTextLayout> prepared,
    bool                                    preserveSelection) {
    std::size_t byteCount = 0;
    for (auto& run : runs) {
        if (!ValidateRun(run, byteCount)) {
            return false;
        }
    }
    const auto prefix =
        static_cast<std::size_t>(std::ranges::mismatch(runs_, runs).in1 - runs_.begin());
    if (prefix == runs_.size() && prefix == runs.size()) {
        if (prepared && !prepared->NeedsBuild()) {
            layout_           = std::move(*prepared);
            layout_direction_ = GetWritingDirection();
            InvalidateMeasurement();
        }
        if (preserveSelection) {
            return true;
        }
        dragging_               = false;
        const bool hadSelection = anchor_ != caret_;
        anchor_ = caret_ = 0;
        if (hadSelection) {
            NotifySelectionChanged();
        }
        return true;
    }
    const auto  remaining = std::min(runs_.size(), runs.size()) - prefix;
    std::size_t suffix    = 0;
    while (suffix < remaining &&
           runs_[runs_.size() - 1 - suffix] == runs[runs.size() - 1 - suffix]) {
        ++suffix;
    }

    const auto                prefixEnd    = prefix == 0 ? 0 : run_ends_[prefix - 1];
    const auto                oldSuffixRun = runs_.size() - suffix;
    const auto                newSuffixRun = runs.size() - suffix;
    const auto                oldSuffix    = oldSuffixRun == 0 ? 0 : run_ends_[oldSuffixRun - 1];
    const std::u16string_view previous     = text_;
    std::u16string            text(previous.substr(0, prefixEnd));
    std::vector<std::size_t>  runEnds;
    runEnds.reserve(runs.size());
    runEnds.insert(runEnds.end(), run_ends_.begin(), run_ends_.begin() + prefix);
    const auto changedImage = std::ranges::lower_bound(images_, prefix, {}, &InlineImage::run_);
    std::vector<InlineImage> images(images_.begin(), changedImage);
    for (auto index = prefix; index < newSuffixRun; ++index) {
        const auto& run   = runs[index];
        auto        utf16 = Detail::ToUtf16(run.text_);
        if (!run.text_.empty() && (utf16.empty() || !Detail::IsWellFormedUtf16(utf16))) {
            return false;
        }
        if (run.image_) {
            images.push_back({text.size(), index});
            text.push_back(RichStrings::kObjectReplacement[0]);
        } else {
            text.append(utf16);
        }
        runEnds.push_back(text.size());
    }
    const auto newSuffix = text.size();
    text.append(previous.substr(oldSuffix));
    for (auto index = oldSuffixRun; index < run_ends_.size(); ++index) {
        runEnds.push_back(newSuffix + (run_ends_[index] - oldSuffix));
    }

    /*
     * Rebase both image indices so paint and clipboard export agree after the edit.
     */
    for (auto image = std::lower_bound(
             changedImage,
             images_.end(),
             oldSuffixRun,
             [](const InlineImage& entry, std::size_t run) { return entry.run_ < run; });
         image != images_.end();
         ++image) {
        images.push_back(
            {newSuffix + (image->offset_ - oldSuffix),
             newSuffixRun + (image->run_ - oldSuffixRun)});
    }
    if (prepared && !prepared->NeedsBuild()) {
        layout_           = std::move(*prepared);
        layout_direction_ = GetWritingDirection();
    } else {
        layout_.RetainOutsideChange(prefixEnd, oldSuffix, newSuffix, oldSuffixRun, newSuffixRun);
    }
    document_bytes_ = byteCount;

    const bool sameSelectionSpace = preserveSelection && text_ == text;
    runs_                         = std::move(runs);
    text_                         = std::move(text);
    images_                       = std::move(images);
    run_ends_                     = std::move(runEnds);
    const bool selectionCleared   = !sameSelectionSpace && anchor_ != caret_;
    if (!sameSelectionSpace) {
        grapheme_breaks_.clear();
        dragging_ = false;
        anchor_ = caret_ = 0;
    }
    InvalidateMeasurement();
    InvalidateAccessibilityTree();
    if (selectionCleared) {
        NotifySelectionChanged();
    }
    return true;
}

/**
 * @brief Replace a run interval, retaining the layout and selection of unaffected text.
 * @param first First run being replaced.
 * @param count Number of removed runs.
 * @param replacement Owned new runs.
 * @return True after validation and commit.
 */
bool RichText::ReplaceRuns(
    std::size_t              first,
    std::size_t              count,
    std::vector<RichTextRun> replacement) {
    if (first > runs_.size() || count > runs_.size() - first) {
        return false;
    }
    if (count == 0 && replacement.empty()) {
        return true;
    }
    const auto limit      = first + count;
    const auto nextLimit  = first + replacement.size();
    const auto head       = first != 0 ? run_ends_[first - 1] : 0;
    const auto tail       = limit != 0 ? run_ends_[limit - 1] : 0;
    auto       totalBytes = document_bytes_;
    for (auto index = first; index < limit; ++index) {
        totalBytes -= RunBytes(runs_[index]);
    }

    std::u16string           insertion;
    std::vector<std::size_t> newEnds;
    std::vector<InlineImage> newImages;
    newEnds.reserve(replacement.size());
    for (std::size_t index = 0; index < replacement.size(); ++index) {
        auto& run = replacement[index];
        if (!ValidateRun(run, totalBytes)) {
            return false;
        }
        auto units = Detail::ToUtf16(run.text_);
        if (!run.text_.empty() && (units.empty() || !Detail::IsWellFormedUtf16(units))) {
            return false;
        }
        if (run.image_) {
            newImages.push_back({head + insertion.size(), first + index});
            insertion.push_back(RichStrings::kObjectReplacement[0]);
        } else {
            insertion.append(units);
        }
        newEnds.push_back(head + insertion.size());
    }
    const auto newTail    = head + insertion.size();
    const auto imageFirst = static_cast<std::size_t>(
        std::ranges::lower_bound(images_, first, {}, &InlineImage::run_) - images_.begin());
    const auto imageLast = static_cast<std::size_t>(
        std::ranges::lower_bound(images_, limit, {}, &InlineImage::run_) - images_.begin());
    const auto runCount = runs_.size() - count + replacement.size();

    ReserveForEdit(text_, text_.size() - (tail - head) + insertion.size());
    ReserveForEdit(runs_, runCount);
    ReserveForEdit(run_ends_, runCount);
    ReserveForEdit(images_, images_.size() - (imageLast - imageFirst) + newImages.size());
    text_.replace(head, tail - head, insertion);

    if (count == replacement.size()) {
        std::move(replacement.begin(), replacement.end(), runs_.begin() + first);
        std::copy(newEnds.begin(), newEnds.end(), run_ends_.begin() + first);
    } else {
        const auto at = runs_.erase(runs_.begin() + first, runs_.begin() + limit);
        runs_.insert(
            at,
            std::make_move_iterator(replacement.begin()),
            std::make_move_iterator(replacement.end()));
        const auto endAt = run_ends_.erase(run_ends_.begin() + first, run_ends_.begin() + limit);
        run_ends_.insert(endAt, newEnds.begin(), newEnds.end());
    }
    if (tail != newTail) {
        for (auto end = run_ends_.begin() + nextLimit; end != run_ends_.end(); ++end) {
            *end = newTail + (*end - tail);
        }
    }
    if (tail != newTail || limit != nextLimit) {
        for (auto image = images_.begin() + imageLast; image != images_.end(); ++image) {
            image->offset_ = newTail + (image->offset_ - tail);
            image->run_    = nextLimit + (image->run_ - limit);
        }
    }
    if (imageLast != imageFirst || !newImages.empty()) {
        const auto at = images_.erase(images_.begin() + imageFirst, images_.begin() + imageLast);
        images_.insert(at, newImages.begin(), newImages.end());
    }

    layout_.RetainOutsideChange(head, tail, newTail, limit, nextLimit);
    document_bytes_ = totalBytes;
    grapheme_breaks_.clear();
    const auto rebase = [&](std::size_t offset) {
        if (offset <= head) {
            return offset;
        }
        return offset < tail ? newTail : newTail + (offset - tail);
    };
    const auto anchor = rebase(anchor_);
    const auto caret  = rebase(caret_);
    dragging_         = false;
    InvalidateMeasurement();
    InvalidateAccessibilityTree();
    SetSelection(anchor, caret);
    return true;
}

/**
 * @brief Borrow the UTF-16 selection coordinate space.
 * @return Text and image placeholders until the next document change.
 */
std::u16string_view RichText::GetText() const noexcept {
    return text_;
}

/**
 * @brief Update selection support and clear the current selection when disabled.
 * @param selectable Whether pointer and programmatic selection are enabled.
 */
void RichText::SetSelectable(bool selectable) {
    if (selectable_ == selectable) {
        return;
    }
    selectable_ = selectable;
    InvalidateAccessibilityTree();
    if (!selectable_) {
        dragging_           = false;
        const bool selected = anchor_ != caret_;
        anchor_ = caret_ = 0;
        if (selected) {
            NotifySelectionChanged();
        }
    }
}

/**
 * @brief Report whether selection and copying are enabled.
 * @return True when selection is permitted.
 */
bool RichText::IsSelectable() const noexcept {
    return selectable_;
}

/**
 * @brief Snap programmatic and pointer selections to complete graphemes.
 * @param anchor Fixed UTF-16 endpoint.
 * @param caret Moving UTF-16 endpoint.
 */
void RichText::SetSelection(std::size_t anchor, std::size_t caret) {
    if (!selectable_) {
        return;
    }
    const auto first = AlignOffset(std::min(anchor, caret), false);
    const auto last  = anchor == caret ? first : AlignOffset(std::max(anchor, caret), true);
    const auto next  = anchor > caret ? std::pair{last, first} : std::pair{first, last};
    if (next != std::pair{anchor_, caret_}) {
        anchor_ = next.first;
        caret_  = next.second;
        NotifySelectionChanged();
    }
}

/**
 * @brief Order the selection without disturbing the drag anchor.
 * @return Half-open UTF-16 range.
 */
std::pair<std::size_t, std::size_t> RichText::GetSelection() const noexcept {
    return std::minmax(anchor_, caret_);
}

/**
 * @brief Return the selected text in the application-facing encoding.
 * @return UTF-8 selection with image alternate text and original hard breaks.
 */
std::string RichText::GetSelectedText() const {
    const auto [first, last] = GetSelection();
    return Detail::ToUtf8(ReadPlainText(first, last));
}

/**
 * @brief Locate the link assigned to the underlying displayed run.
 * @param offset UTF-16 position in the document.
 * @return Owned destination, if the character is linked.
 */
std::optional<std::string> RichText::GetLink(std::size_t offset) const {
    const auto end = std::ranges::upper_bound(run_ends_, offset);
    if (end == run_ends_.end()) {
        return {};
    }
    const auto& link = runs_[static_cast<std::size_t>(end - run_ends_.begin())].link_;
    return link.empty() ? std::nullopt : std::optional(link);
}

/**
 * @brief Route copy through the focused host.
 * @return True when the host handled the command.
 */
bool RichText::CopySelection() {
    return selectable_ && anchor_ != caret_ && RequestFocus() &&
           DispatchFocusedTextCommand(TextCommand::COPY);
}

/**
 * @brief Report the wrapped height and width occupied by the largest line.
 * @param width Content width assigned by Yoga, or absent for intrinsic measurement.
 * @return Measured content extent in logical pixels.
 */
SkSize RichText::MeasureContentForWidth(std::optional<float> width) const {
    if (text_.empty()) {
        return SkSize::Make(0, 0);
    }

    /*
     * Finite intrinsic probe keeps right and center alignment well-defined in Skia.
     */
    const auto natural = EnsureLayout(std::max(1.f, width.value_or(static_cast<float>(INT_MAX))));
    return SkSize::Make(std::ceil(natural.width()), natural.height());
}

/**
 * @brief Paint all visible content on the host's existing Skia canvas.
 * @param canvas The view-local renderer.
 * @param bounds Full local element bounds.
 */
void RichText::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    static_cast<void>(bounds);
    const auto content = GetLayoutContentBounds();
    if (content.isEmpty() || text_.empty()) {
        return;
    }
    static_cast<void>(EnsureLayout(std::max(1.f, content.width())));
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.clipRect(content);
    canvas.translate(content.left(), content.top());
    layout_.Paint(
        canvas,
        runs_,
        selectable_ ? GetSelection() : std::pair<std::size_t, std::size_t>{},
        selection_color_);
}

/**
 * @brief Turn a pointer press and its captured moves into a text selection.
 * @param event Primary pointer event.
 * @return True for the selection gesture.
 */
bool RichText::OnPointer(const PointerEvent& event) {
    using Type = PointerEvent::Type;
    if (event.type_ == Type::CANCEL) {
        return std::exchange(dragging_, false);
    }
    if (event.type_ == Type::SCROLL || (!dragging_ && event.type_ != Type::DOWN) ||
        !AcceptsFocus()) {
        return false;
    }
    const auto hit      = HitIndex(SkPoint::Make(event.x_, event.y_));
    const bool activate = event.type_ == Type::UP && hit == anchor_ && anchor_ == caret_;
    dragging_           = event.type_ != Type::UP;
    SetSelection(event.type_ == Type::DOWN ? hit : anchor_, hit);
    if (activate && HasEventSubscriber(RichStrings::kLinkActivated)) {
        if (const auto link = HitLink({event.x_, event.y_}); !link.empty()) {
            static_cast<void>(EmitEvent(RichStrings::kLinkActivated, std::string(link)));
        }
    }
    return true;
}

/**
 * @brief Offer localized selection commands without moving the current selection.
 * @param position Menu location in local pixels.
 * @return True if the tool-window popup opened.
 */
bool RichText::OnContextMenu(SkPoint position) {
#if !defined(XOS_UI_DISABLE_VIEW_MENU_WINDOW)
    if (!AcceptsFocus() || !RequestFocus()) {
        return false;
    }
    const auto weak   = weak_from_this();
    const auto action = [weak](TextCommand command) {
        return [weak, command] {
            if (const auto element = weak.lock()) {
                static_cast<RichText&>(*element).DispatchFocusedTextCommand(command);
            }
        };
    };
    const auto& locale = LocalizationManager::GetInstance();
    auto        style  = MenuStyle::FromAppearance(GetWindowAppearance());
    style.width_       = 184;
    return MenuWindow::Open(
        *this,
        {
            {.text_      = locale.Format(RichStrings::kCopyId).value_or(RichStrings::kCopyLabel),
             .on_select_ = action(TextCommand::COPY),
             .enabled_   = anchor_ != caret_},
            {.text_ =
                 locale.Format(RichStrings::kSelectAllId).value_or(RichStrings::kSelectAllLabel),
             .on_select_ = action(TextCommand::SELECT_ALL)}
    },
        position,
        style);
#else
    return Element::OnContextMenu(position);
#endif
}

/**
 * @brief Expose nonempty selectable documents to keyboard navigation.
 * @return True when selection is supported.
 */
bool RichText::AcceptsFocus() const noexcept {
    return selectable_ && !text_.empty();
}

/**
 * @brief Advertise text selection using the platform's I-beam.
 * @return TEXT for a selectable view, AUTO otherwise.
 */
CursorKind RichText::GetDefaultCursorKind() const noexcept {
    return AcceptsFocus() ? CursorKind::TEXT : CursorKind::AUTO;
}

/**
 * @brief Advertise link activation while preserving the I-beam during selection.
 * @param position Pointer in local logical pixels.
 * @param captured True when the document owns the gesture.
 * @return Hand for a link, I-beam for selectable text, or AUTO for passive content.
 */
CursorKind RichText::GetDefaultCursorKindAt(SkPoint position, bool captured) const noexcept {
    if (captured) {
        return dragging_ ? CursorKind::TEXT : CursorKind::AUTO;
    }
    if (HasEventSubscriber(RichStrings::kLinkActivated) && !HitLink(position).empty()) {
        return CursorKind::POINTER;
    }
    return GetDefaultCursorKind();
}

/**
 * @brief End dragging when the view loses focus.
 * @param focused New focus state.
 */
void RichText::OnFocusChanged(bool focused) {
    if (!focused) {
        dragging_ = false;
    }
}

/**
 * @brief Accept selection commands while leaving all editing operations disabled.
 * @param event Native text input or command.
 * @return True for a handled select-all or escape command.
 */
bool RichText::OnTextInput(const TextInputEvent& event) {
    if (!AcceptsFocus() || event.type_ != TextInputEvent::Type::COMMAND) {
        return false;
    }
    if (event.command_ == TextCommand::SELECT_ALL) {
        SetSelection(0, text_.size());
        return true;
    }
    if (event.command_ == TextCommand::ESCAPE && anchor_ != caret_) {
        SetSelection(caret_, caret_);
        return true;
    }
    return false;
}

/**
 * @brief Supply selected read-only text to the native clipboard.
 * @return Optional UTF-16 selection with image descriptions.
 */
std::optional<std::u16string> RichText::ReadOnlyClipboardSelection() const {
    if (!selectable_) {
        return std::nullopt;
    }
    const auto [first, last] = GetSelection();
    return ReadPlainText(first, last);
}

/**
 * @brief Expose the text as a non-editable accessible label.
 * @return LABEL.
 */
AccessibilityRole RichText::GetAccessibilityRole() const noexcept {
    return AccessibilityRole::LABEL;
}

/**
 * @brief Describe the displayed document with accessible inline image descriptions.
 * @param node Output accessibility snapshot.
 */
void RichText::DescribeAccessibility(AccessibilityNode& node) const {
    node.name_ = Detail::ToUtf8(ReadPlainText(0, text_.size()));
}

/**
 * @brief Build the document on demand and reflow retained shapes at the requested width.
 * @param width Resolved wrap width in logical pixels.
 * @return Measured content extent.
 */
SkSize RichText::EnsureLayout(float width) const {
    const auto direction = GetWritingDirection();
    if (layout_direction_ != direction) {
        layout_.Reset();
        layout_direction_ = direction;
    }
    if (layout_.NeedsBuild() && !text_.empty()) {
        layout_.Build(text_, runs_, run_ends_, GetLayoutRequest().style_);
    }
    return layout_.Layout(width);
}

/**
 * @brief Capture typography without letting a worker reach into the live element tree.
 * @return By-value style and logical wrap width.
 */
Detail::RichTextLayoutRequest RichText::GetLayoutRequest() const {
    TextStyle defaults;
    defaults.setFontSize(font_size_);
    defaults.setColor(text_color_);
    Detail::ApplyTextAppearance(defaults, appearance_.get());
    ParagraphStyle style;
    style.setTextStyle(defaults);
    style.setTextDirection(
        GetWritingDirection() == YGDirectionRTL ? TextDirection::kRtl : TextDirection::kLtr);
    style.setTextAlign(alignment_);
    return {GetLayoutContentBounds().width(), std::move(style)};
}

/**
 * @brief Drop shaping and mark the Yoga measurement and pixels dirty.
 */
void RichText::ResetLayout() noexcept {
    layout_.Reset();
    InvalidateMeasurement();
}

/**
 * @brief Map a point through the same paragraph and padding used to draw the document.
 * @param position Local pointer position in logical pixels.
 * @return A selectable UTF-16 offset.
 */
std::size_t RichText::HitIndex(SkPoint position) const {
    const auto content = GetLayoutContentBounds();
    static_cast<void>(EnsureLayout(std::max(1.f, content.width())));
    const auto [offset, forward] = layout_.HitIndex(
        SkPoint::Make(position.x() - content.left(), position.y() - content.top()));
    return AlignOffset(offset, forward);
}

/**
 * @brief Resolve the linked run for the glyph actually under the pointer.
 * @param position Pointer in local logical pixels.
 * @return Borrowed destination or an empty view.
 */
std::string_view RichText::HitLink(SkPoint position) const noexcept {
    const auto content = GetLayoutContentBounds();
    if (!content.contains(position.x(), position.y())) {
        return {};
    }
    const auto glyph =
        layout_.HitGlyph({position.x() - content.left(), position.y() - content.top()});
    if (!glyph) {
        return {};
    }
    const auto end = std::ranges::upper_bound(run_ends_, *glyph);
    return end == run_ends_.end() ? std::string_view{}
                                  : runs_[static_cast<std::size_t>(end - run_ends_.begin())].link_;
}

/**
 * @brief Index Unicode graphemes only when partial selection first needs them.
 * @param offset Requested UTF-16 position.
 * @param forward True to round toward the following boundary.
 * @return UTF-16 offset outside any grapheme.
 */
std::size_t RichText::AlignOffset(std::size_t offset, bool forward) const {
    if (offset == 0 || offset >= text_.size()) {
        return std::min(offset, text_.size());
    }
    const auto simple = [](char16_t unit) {
        return (unit >= u' ' && unit <= u'~') || (unit >= u'\u4e00' && unit <= u'\u9fff');
    };

    /*
     * Ordinary Latin and Han neighbors cannot join across this boundary.
     */
    if (simple(text_[offset - 1]) && simple(text_[offset])) {
        return offset;
    }
    if (grapheme_breaks_.empty()) {
        auto unicode = Detail::GetTextUnicode();
        auto breaks  = unicode->makeBreakIterator(SkUnicode::BreakType::kGraphemes);
        if (breaks && breaks->setText(text_.data(), static_cast<int>(text_.size()))) {
            for (auto at = breaks->first(); !breaks->isDone(); at = breaks->next()) {
                grapheme_breaks_.push_back(static_cast<std::size_t>(at));
            }
        }
        if (grapheme_breaks_.empty() || grapheme_breaks_.back() != text_.size()) {
            grapheme_breaks_.push_back(text_.size());
        }
    }
    const auto match = std::ranges::lower_bound(grapheme_breaks_, offset);
    if (*match == offset || forward) {
        return *match;
    }
    return match == grapheme_breaks_.begin() ? 0 : *std::prev(match);
}

/**
 * @brief Preserve native selection offsets while exporting image alternate text.
 * @param first Inclusive UTF-16 start.
 * @param last Exclusive UTF-16 end.
 * @return Plain UTF-16 text of that range.
 */
std::u16string RichText::ReadPlainText(std::size_t first, std::size_t last) const {
    const std::u16string_view source = text_;
    auto           image = std::ranges::lower_bound(images_, first, {}, &InlineImage::offset_);
    std::u16string result;
    result.reserve(last - first);
    for (; image != images_.end() && image->offset_ < last; ++image) {
        result.append(source.substr(first, image->offset_ - first));
        result.append(Detail::ToUtf16(runs_[image->run_].text_));
        first = image->offset_ + 1;
    }
    result.append(source.substr(first, last - first));
    return result;
}

/**
 * @brief Invalidate selection paint and dispatch a bubbling application event.
 */
void RichText::NotifySelectionChanged() {
    Invalidate();
    if (HasEventSubscriber(RichStrings::kSelectionChanged)) {
        static_cast<void>(EmitEvent(RichStrings::kSelectionChanged));
    }
}

}
