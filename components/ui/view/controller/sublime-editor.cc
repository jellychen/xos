/**
 * @file sublime-editor.cc
 * @brief Implements the source editor's commands, gutter and source highlighting.
 */

#include "sublime-editor.h"

#include "../../attr/attributes.h"
#include "../../platform/system-fonts.h"
#include "../../platform/unicode.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"

#include <algorithm>
#include <charconv>
#include <new>

namespace XOS::UI {
namespace {

/**
 * @brief Default monospace family available on the desktop.
 */
#if defined(__APPLE__)
constexpr auto kMonospace = "Menlo";
#elif defined(_WIN32)
constexpr auto kMonospace = "Consolas";
#else
constexpr auto kMonospace = "DejaVu Sans Mono";
#endif

/**
 * @brief Hard line breaks recognized by the source editor.
 */
constexpr std::u16string_view kLineBreaks = u"\r\n\u2028\u2029";

/**
 * @brief Append hard-line starts by scanning between two known physical boundaries.
 * @param text Current committed document.
 * @param first First code unit to scan.
 * @param last Exclusive end of the scan.
 * @param starts Receives line starts in document UTF-16 coordinates.
 */
void AppendLineStarts(
    std::u16string_view       text,
    std::size_t               first,
    std::size_t               last,
    std::vector<std::size_t>& starts) {
    const auto prefix = text.substr(0, last);
    for (auto end = prefix.find_first_of(kLineBreaks, first); end != std::u16string_view::npos;
         end      = prefix.find_first_of(kLineBreaks, end)) {
        const bool crlf = prefix[end] == u'\r' && end + 1 < last && prefix[end + 1] == u'\n';
        end += crlf ? 2 : 1;
        starts.push_back(end);
    }
}

/**
 * @brief Test whether an ASCII code unit is a JSON digit.
 * @param codeUnit Code unit to test.
 * @return True for decimal digits.
 */
bool IsDigit(char16_t codeUnit) noexcept {
    return codeUnit >= u'0' && codeUnit <= u'9';
}

/**
 * @brief Scan the current JSON string without carrying malformed quotes across lines.
 * @param text Text of the visible shaping block.
 * @param start Offset of its opening quote.
 * @return First code unit after the string.
 */
std::size_t ScanString(std::u16string_view text, std::size_t start) noexcept {
    bool escaped = false;
    for (auto end = start + 1; end < text.size(); ++end) {
        const auto codeUnit = text[end];
        if (kLineBreaks.find(codeUnit) != std::u16string_view::npos) {
            return end;
        }
        if (!escaped && codeUnit == u'"') {
            return end + 1;
        }
        escaped = !escaped && codeUnit == u'\\';
    }
    return text.size();
}

/**
 * @brief Scan a numeric run, including incomplete exponents while the user types.
 * @param text Text of the visible shaping block.
 * @param start Offset of its leading digit or minus sign.
 * @return First code unit outside the numeric run.
 */
std::size_t ScanNumber(std::u16string_view text, std::size_t start) noexcept {
    auto end = start + 1;
    while (end < text.size() &&
           (IsDigit(text[end]) ||
            std::u16string_view(u".eE+-").find(text[end]) != std::u16string_view::npos)) {
        ++end;
    }
    return end;
}

}

/**
 * @brief Install the source editor's default format and large-document capacity.
 */
SublimeEditor::SublimeEditor() {
    static_cast<void>(SetMultiline(true));
    TextField::SetAttribute("max-length", "8388608");
    TextField::SetAttribute("font-family", kMonospace);
    TextField::SetAttribute("font-size", "14");
    TextField::SetAttribute("text-color", "#F8F8F2");
    TextField::SetAttribute("accent-color", "#B8B687");
    TextField::SetAttribute("outline-color", "#3B3E35");
    TextField::SetAttribute("vertical-scrollbar", "true");
    TextField::SetAttribute("scrollbar-thumb-color", "#77786C");
    TextField::SetAttribute("scrollbar-track-color", "#272822");
    SetBackground(0xff272822);
}

/**
 * @brief Parse source editing, gutter and syntax configuration.
 * @param name Declarative attribute name.
 * @param value UTF-8 attribute value.
 * @return True when the attribute is valid and applied.
 */
bool SublimeEditor::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "language") {
        if (value != "plain" && value != "json" && value != "cpp") {
            return false;
        }
        language_ = value == "cpp"    ? Language::CPP
                    : value == "json" ? Language::JSON
                                      : Language::PLAIN;
        InvalidateTextPresentation();
        return true;
    }
    if (name == "tab-width") {
        if (value.empty()) {
            return false;
        }
        std::size_t width = 0;
        const auto* end   = value.data() + value.size();
        const auto  parse = std::from_chars(value.data(), end, width);
        if (parse.ec != std::errc{} || parse.ptr != end || width < 1 || width > 16) {
            return false;
        }
        tab_width_ = width;
        return true;
    }
    if (name == "line-numbers" || name == "tab-indents" || name == "multiline") {
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        if (name == "multiline") {
            return *enabled && SetMultiline(true);
        }
        if (name == "line-numbers") {
            SetLineNumbersVisible(*enabled);
        } else {
            tab_indents_ = *enabled;
        }
        return true;
    }
    if (name == "input-type") {
        return value == "text" && SetInputType(InputType::TEXT);
    }
    if (name == "gutter-color" || name == "gutter-background") {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        (name == "gutter-color" ? gutter_color_ : gutter_background_) = *color;
        Invalidate();
        return true;
    }
    constexpr std::pair<std::string_view, SkColor SublimeEditor::*> kTokenColors[]{
        {  "string-color",   &SublimeEditor::string_color_},
        {  "number-color",   &SublimeEditor::number_color_},
        { "literal-color",  &SublimeEditor::literal_color_},
        { "keyword-color",  &SublimeEditor::keyword_color_},
        {    "type-color",     &SublimeEditor::type_color_},
        {"function-color", &SublimeEditor::function_color_},
        { "comment-color",  &SublimeEditor::comment_color_},
    };
    for (const auto& [attribute, target] : kTokenColors) {
        if (name == attribute) {
            const auto color = Detail::ParseColor(value);
            if (!color) {
                return false;
            }
            this->*target = *color;
            InvalidateTextPresentation();
            return true;
        }
    }
    return TextField::SetAttribute(name, value);
}

/**
 * @brief Show or hide the gutter while retaining the current scroll position.
 * @param visible True to reserve space for the gutter.
 */
void SublimeEditor::SetLineNumbersVisible(bool visible) noexcept {
    if (show_line_numbers_ != visible) {
        show_line_numbers_ = visible;
        Invalidate();
    }
}

/**
 * @brief Query the visibility of logical line numbers.
 * @return True when the gutter is visible.
 */
bool SublimeEditor::AreLineNumbersVisible() const noexcept {
    return show_line_numbers_;
}

/**
 * @brief Find a literal match and reveal it via the field's normal selection path.
 * @param needle Nonempty UTF-8 search text.
 * @param backward True to search toward the beginning of the document.
 * @return True when a match is selected.
 */
bool SublimeEditor::Find(std::string_view needle, bool backward) {
    const auto search = Detail::ToUtf16(needle);
    const auto text   = GetCommittedTextView();
    if (search.empty() || search.size() > text.size()) {
        return false;
    }
    const auto state = QueryTextInputState(TextInputQuery::SUMMARY);
    const auto first = std::min(state.anchor_, state.caret_);
    auto       match = std::u16string_view::npos;
    if (backward) {
        if (first >= search.size()) {
            match = text.rfind(search, first - search.size());
        }
        if (match == std::u16string_view::npos) {
            match = text.rfind(search);
        }
    } else {
        match = text.find(search, std::max(state.anchor_, state.caret_));
        if (match == std::u16string_view::npos) {
            match = text.find(search);
        }
    }
    if (match == std::u16string_view::npos) {
        return false;
    }
    RequestFocus();
    SetSelection(match, match + search.size());
    return true;
}

/**
 * @brief Move the caret to the beginning of a logical line.
 * @param line One-based logical line number.
 * @return True when the requested line exists.
 */
bool SublimeEditor::GoToLine(std::size_t line) {
    RefreshLines();
    if (line == 0 || line > line_starts_.size()) {
        return false;
    }
    const auto offset = line_starts_[line - 1];
    RequestFocus();
    SetSelection(offset, offset);
    return true;
}

/**
 * @brief Read the number of hard lines in the committed document.
 * @return Count including the empty document's initial line.
 */
std::size_t SublimeEditor::GetLineCount() const {
    RefreshLines();
    return line_starts_.size();
}

/**
 * @brief Allow the native command dispatcher to route Tab into the editor.
 * @return True when Tab controls indentation.
 */
bool SublimeEditor::AcceptsTabInput() const noexcept {
    return tab_indents_ && !HasMarkedText();
}

/**
 * @brief Handle source editing commands and defer native input to the shared text field.
 * @param event Input event routed by the element host.
 * @return True when handled.
 */
bool SublimeEditor::OnTextInput(const TextInputEvent& event) {
    if (event.type_ == TextInputEvent::Type::COMMAND && !HasMarkedText()) {
        if (event.command_ == TextCommand::TAB && tab_indents_) {
            return Indent(event.extend_);
        }
        if (event.command_ == TextCommand::ENTER) {
            return InsertNewline();
        }
    }
    return TextField::OnTextInput(event);
}

/**
 * @brief Reserve a fixed-width margin for logical line numbers.
 * @return Width in logical pixels.
 */
float SublimeEditor::GetTextGutterWidth() const noexcept {
    return show_line_numbers_ ? 64.f : 0.f;
}

/**
 * @brief Paint numbers alongside their first visible baseline.
 * @param canvas Element-local Skia destination.
 * @param viewport Text content rectangle.
 * @param originY Vertical document origin.
 */
void SublimeEditor::PaintTextGutter(SkCanvas& canvas, const SkRect& viewport, float originY) {
    const auto right = viewport.left();
    const auto left  = right - GetTextGutterWidth();
    const auto lane  = SkRect::MakeLTRB(left, viewport.top(), right, viewport.bottom());
    canvas.save();
    canvas.clipRect(lane);
    SkPaint paint;
    paint.setColor(gutter_background_);
    canvas.drawRect(lane, paint);
    paint.setColor(gutter_color_);
    paint.setAntiAlias(true);

    static const SkFont font(
        GetSystemFontManager()->matchFamilyStyle(kMonospace, SkFontStyle()), 11);
    RefreshLines();
    VisitVisibleTextLines(viewport, originY, [&](std::size_t offset, float baseline) {
        const auto line = LineAt(offset);
        if (line_starts_[line] != offset) {
            return;
        }
        const auto number = std::to_string(line + 1);
        const auto width  = font.measureText(number.data(), number.size(), SkTextEncoding::kUTF8);
        canvas.drawSimpleText(
            number.data(),
            number.size(),
            SkTextEncoding::kUTF8,
            right - width - 12,
            baseline,
            font,
            paint);
    });
    canvas.restore();
}

/**
 * @brief Apply syntax colors without changing the source text's offsets.
 * @param builder Borrowed Skia paragraph builder.
 * @param text UTF-16 paragraph or block.
 * @param style Base appearance shared with the rest of the field.
 * @param context Borrowed lexical state from the preceding C++ block.
 */
void SublimeEditor::AppendParagraphText(
    skia::textlayout::ParagraphBuilder& builder,
    const std::u16string&               text,
    const skia::textlayout::TextStyle&  style,
    std::u16string_view                 context) const {
    if (language_ == Language::PLAIN) {
        TextField::AppendParagraphText(builder, text, style, context);
        return;
    }

    auto plainStart = std::size_t{0};
    const auto append     = [&](std::size_t start, std::size_t end, SkColor color) {
        if (plainStart < start) {
            builder.addText(text.substr(plainStart, start - plainStart));
        }
        auto tokenStyle = style;
        tokenStyle.setColor(color);
        builder.pushStyle(tokenStyle);
        builder.addText(text.substr(start, end - start));
        builder.pop();
        plainStart = end;
    };
    if (language_ == Language::CPP) {
        const SkColor colors[]{
            keyword_color_,
            type_color_,
            function_color_,
            string_color_,
            number_color_,
            comment_color_};
        Detail::VisitCppTokens(
            text, context, [&](std::size_t start, std::size_t end, Detail::CppToken token) {
                append(start, end, colors[static_cast<std::size_t>(token)]);
            });
    } else {
        for (auto start = std::size_t{0}; start < text.size();) {
            const auto codeUnit = text[start];
            auto       end      = start;
            auto       color    = literal_color_;
            if (codeUnit == u'"') {
                end   = ScanString(text, start);
                color = string_color_;
            } else if (
                IsDigit(codeUnit) ||
                (codeUnit == u'-' && start + 1 < text.size() && IsDigit(text[start + 1]))) {
                end   = ScanNumber(text, start);
                color = number_color_;
            } else if (
                text.compare(start, 4, u"true") == 0 || text.compare(start, 4, u"null") == 0) {
                end = start + 4;
            } else if (text.compare(start, 5, u"false") == 0) {
                end = start + 5;
            }
            if (start == end) {
                ++start;
            } else {
                append(start, end, color);
                start = end;
            }
        }
    }
    if (plainStart < text.size()) {
        builder.addText(text.substr(plainStart));
    }
}

/**
 * @brief Look up the delimiter still open before an independently shaped C++ block.
 * @param offset Committed UTF-16 start of the block.
 * @return Borrowed delimiter or empty when the block starts in ordinary source.
 */
std::u16string_view SublimeEditor::GetParagraphContext(std::size_t offset) const {
    if (language_ != Language::CPP || offset == 0) {
        return {};
    }
    const auto state    = QueryTextInputState(TextInputQuery::SUMMARY);
    const auto revision = state.document_revision_.value_or(state.revision_);
    if (syntax_revision_ != revision) {
        // Keep the hard-line boundaries available even while the gutter is hidden.
        RefreshLines();
        Detail::IndexCppContinuations(GetCommittedTextView(), cpp_continuations_);
        syntax_revision_ = revision;
    }
    const auto next =
        std::ranges::lower_bound(cpp_continuations_, offset, {}, &Detail::CppContinuation::first_);
    if (next == cpp_continuations_.begin() || offset >= std::prev(next)->last_) {
        return {};
    }
    return std::prev(next)->delimiter_;
}

/**
 * @brief Rescan the affected physical lines after a committed replacement.
 * @param offset Start of the replacement in UTF-16 code units.
 * @param erased Number of old code units removed.
 * @param inserted Number of new code units inserted.
 * @param revision Revision after the replacement.
 */
void SublimeEditor::OnCommittedTextSpliced(
    std::size_t   offset,
    std::size_t   erased,
    std::size_t   inserted,
    std::uint64_t revision) noexcept {
    if (line_starts_.empty() || line_revision_ != revision - 1) {
        return;
    }
    const auto text = GetCommittedTextView();
    // Retain the line containing the preceding unit to catch CRLF joins or splits.
    const auto line      = LineAt(offset - (offset > 0));
    const auto first     = line_starts_[line];
    const auto suffix    = std::ranges::upper_bound(line_starts_, offset + erased);
    const bool hasSuffix = suffix != line_starts_.end();
    const auto oldEnd    = hasSuffix ? *suffix : text.size() - inserted + erased;
    const auto newEnd    = oldEnd - erased + inserted;
    // The first unchanged line start is included in the local scan.
    const auto after = static_cast<std::size_t>(suffix - line_starts_.begin()) + hasSuffix;
    try {
        if (language_ == Language::CPP && syntax_revision_ == revision - 1 &&
            Detail::UpdateCppContinuations(text, first, oldEnd, newEnd, cpp_continuations_)) {
            syntax_revision_ = revision;
        }
        std::vector<std::size_t> replacement;
        AppendLineStarts(text, first, newEnd, replacement);
        const auto begin = line + 1;
        line_starts_.reserve(line_starts_.size() - (after - begin) + replacement.size());
        if (erased != inserted) {
            for (auto next = line_starts_.begin() + after; next != line_starts_.end(); ++next) {
                *next = *next - erased + inserted;
            }
        }
        const auto insertion =
            line_starts_.erase(line_starts_.begin() + begin, line_starts_.begin() + after);
        line_starts_.insert(insertion, replacement.begin(), replacement.end());
        line_revision_ = revision;
    } catch (const std::bad_alloc&) {
        // The committed edit has already succeeded. Rebuild the derived indexes on demand.
        line_starts_.clear();
        syntax_revision_.reset();
    }
}

/**
 * @brief Index hard lines once per committed revision and count CRLF as one separator.
 */
void SublimeEditor::RefreshLines() const {
    const auto state    = QueryTextInputState(TextInputQuery::SUMMARY);
    const auto revision = state.document_revision_.value_or(state.revision_);
    if (!line_starts_.empty() && line_revision_ == revision) {
        return;
    }
    const auto text = GetCommittedTextView();
    line_starts_.clear();
    line_starts_.push_back(0);
    AppendLineStarts(text, 0, text.size(), line_starts_);
    line_revision_ = revision;
}

/**
 * @brief Lookup a logical line in the current line index.
 * @param offset UTF-16 code unit offset in committed text.
 * @return Zero-based logical line.
 */
std::size_t SublimeEditor::LineAt(std::size_t offset) const {
    return std::upper_bound(line_starts_.begin(), line_starts_.end(), offset) -
           line_starts_.begin() - 1;
}

/**
 * @brief Apply tab insertion or whole-line indentation as one undoable replacement.
 * @param remove True to remove an indentation stop.
 * @return True to consume the Tab command.
 */
bool SublimeEditor::Indent(bool remove) {
    RefreshLines();
    const auto state     = QueryTextInputState(TextInputQuery::SUMMARY);
    const auto text      = GetCommittedTextView();
    const auto first     = std::min(state.anchor_, state.caret_);
    const auto last      = std::max(state.anchor_, state.caret_);
    const auto firstLine = LineAt(first);
    const auto begin     = line_starts_[firstLine];

    TextInputEvent edit;
    edit.type_ = TextInputEvent::Type::REPLACE;
    if (first == last && !remove) {
        edit.replacement_ = std::pair(first, last);
        edit.text_.assign(tab_width_ - ((first - begin) % tab_width_), u' ');
        return TextField::OnTextInput(edit);
    }

    const auto lastLine = LineAt(first == last ? last : last - 1);
    const auto end = lastLine + 1 < line_starts_.size() ? line_starts_[lastLine + 1] : text.size();
    auto       removedAtCaret = std::size_t{0};
    edit.text_.reserve(end - begin);
    for (auto line = firstLine; line <= lastLine; ++line) {
        const auto start = line_starts_[line];
        const auto limit = line == lastLine ? end : line_starts_[line + 1];
        auto       body  = start;
        if (remove) {
            if (body < limit && text[body] == u'\t') {
                ++body;
            } else {
                while (body < limit && body - start < tab_width_ && text[body] == u' ') {
                    ++body;
                }
            }
            if (first == last) {
                removedAtCaret = std::min(body - start, first - start);
            }
        } else {
            edit.text_.append(tab_width_, u' ');
        }
        edit.text_.append(text.substr(body, limit - body));
    }
    if (remove && edit.text_.size() == end - begin) {
        return true;
    }

    edit.replacement_ = std::pair(begin, end);
    const auto newEnd = begin + edit.text_.size();
    if (first == last) {
        edit.selection_after_ = std::pair(first - removedAtCaret, first - removedAtCaret);
    } else {
        edit.selection_after_ =
            state.anchor_ > state.caret_ ? std::pair(newEnd, begin) : std::pair(begin, newEnd);
    }
    return TextField::OnTextInput(edit);
}

/**
 * @brief Insert a source line break with indentation from the preceding fragment.
 * @return True to consume Return.
 */
bool SublimeEditor::InsertNewline() {
    RefreshLines();
    const auto state = QueryTextInputState(TextInputQuery::SUMMARY);
    const auto text  = GetCommittedTextView();
    const auto first = std::min(state.anchor_, state.caret_);
    const auto start = line_starts_[LineAt(first)];
    auto       end   = start;
    while (end < first && (text[end] == u' ' || text[end] == u'\t')) {
        ++end;
    }

    TextInputEvent edit;
    edit.type_        = TextInputEvent::Type::REPLACE;
    edit.replacement_ = std::minmax(state.anchor_, state.caret_);
    edit.text_        = u"\n";
    edit.text_.append(text.substr(start, end - start));
    return TextField::OnTextInput(edit);
}

}
