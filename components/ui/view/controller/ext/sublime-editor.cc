/**
 * @file sublime-editor.cc
 * @brief Implements the source editor's commands, gutter and source highlighting.
 */

#include "sublime-editor.h"

#include "common/container/inlined-vector.h"

#include "sublime-editor-theme.h"
#include "../../attr/attributes.h"
#include "../../../backend/system-fonts.h"
#include "../../../backend/unicode.h"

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
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char     kWhitespaceText[]        = " \t\r\n";
constexpr char16_t kExponentCharacters[]    = u".eE+-";
constexpr char     kDocumentLengthLimit[]   = "8388608";
constexpr char     kTrue[]                  = "true";
constexpr char     kPlain[]                 = "plain";
constexpr char     kJson[]                  = "json";
constexpr char     kCpp[]                   = "cpp";
constexpr char     kCustom[]                = "custom";
constexpr char     kSyntaxPrefix[]          = "syntax-";
constexpr char     kText[]                  = "text";
constexpr char     kSupportedStringQuotes[] = "\"'`";
constexpr char16_t kHorizontalWhitespace[]  = u" \t";
constexpr char16_t kUtf16True[]             = u"true";
constexpr char16_t kNull[]                  = u"null";
constexpr char16_t kFalse[]                 = u"false";
constexpr char16_t kNewline[]               = u"\n";

/**
 * @brief Declarative property names.
 */
constexpr char kMaxLengthAttribute[]          = "max-length";
constexpr char kFontFamilyAttribute[]         = "font-family";
constexpr char kFontSizeAttribute[]           = "font-size";
constexpr char kVerticalScrollbarAttribute[]  = "vertical-scrollbar";
constexpr char kLanguageAttribute[]           = "language";
constexpr char kKeywordColorsAttribute[]      = "keyword-colors";
constexpr char kTabWidthAttribute[]           = "tab-width";
constexpr char kLineNumbersAttribute[]        = "line-numbers";
constexpr char kTabIndentsAttribute[]         = "tab-indents";
constexpr char kMultilineAttribute[]          = "multiline";
constexpr char kInputTypeAttribute[]          = "input-type";
constexpr char kGutterColorAttribute[]        = "gutter-color";
constexpr char kGutterBackgroundAttribute[]   = "gutter-background";
constexpr char kStringColorAttribute[]        = "string-color";
constexpr char kNumberColorAttribute[]        = "number-color";
constexpr char kLiteralColorAttribute[]       = "literal-color";
constexpr char kKeywordColorAttribute[]       = "keyword-color";
constexpr char kTypeColorAttribute[]          = "type-color";
constexpr char kFunctionColorAttribute[]      = "function-color";
constexpr char kCommentColorAttribute[]       = "comment-color";
constexpr char kSyntaxFunctionsAttribute[]    = "syntax-functions";
constexpr char kSyntaxQuotesAttribute[]       = "syntax-quotes";
constexpr char kSyntaxKeywordsAttribute[]     = "syntax-keywords";
constexpr char kSyntaxTypesAttribute[]        = "syntax-types";
constexpr char kSyntaxLiteralsAttribute[]     = "syntax-literals";
constexpr char kSyntaxLineCommentsAttribute[] = "syntax-line-comments";

/**
 * @brief Default values and palette entries.
 */
constexpr char kDefaultFontSize[] = "13";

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
void AppendLineStarts(std::u16string_view text, std::size_t first, std::size_t last, auto& starts) {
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
 * @brief Recognize source word boundaries without splitting Unicode identifiers.
 * @param unit UTF-16 code unit in a physical line.
 * @return True for an identifier code unit.
 */
bool IsSourceWord(char16_t unit) noexcept {
    return IsDigit(unit) || (unit >= u'a' && unit <= u'z') || (unit >= u'A' && unit <= u'Z') ||
           unit == u'_' || (unit >= 0x80 && kLineBreaks.find(unit) == std::u16string_view::npos);
}

/**
 * @brief Visit whitespace-separated entries in declarative syntax configuration.
 * @param value Borrowed UTF-8 attribute value.
 * @param visit Returns false when an entry is invalid.
 * @return True if every entry was accepted.
 */
template <typename Visit>
bool VisitSyntaxEntries(std::string_view value, Visit visit) {
    constexpr std::string_view kWhitespace = kWhitespaceText;
    for (auto start = value.find_first_not_of(kWhitespace); start != value.npos;
         start      = value.find_first_not_of(kWhitespace, start)) {
        const auto end = value.find_first_of(kWhitespace, start);
        if (!visit(value.substr(start, end - start))) {
            return false;
        }
        start = end;
    }
    return true;
}

/**
 * @brief Scan a quoted string without carrying malformed quotes across lines.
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
        if (!escaped && codeUnit == text[start]) {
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
           (IsDigit(text[end]) || std::u16string_view(kExponentCharacters).find(text[end]) !=
                                      std::u16string_view::npos)) {
        ++end;
    }
    return end;
}

/**
 * @brief Scan custom decimal, hexadecimal, binary or octal source numbers.
 * @param text Borrowed text of a shaping block.
 * @param start Offset of a leading digit or decimal point.
 * @return First code unit outside the numeric literal.
 */
std::size_t ScanSourceNumber(std::u16string_view text, std::size_t start) noexcept {
    const auto scanDigits = [&](std::size_t at, char16_t maximum, bool hexadecimal = false) {
        while (at < text.size()) {
            const auto unit = text[at];
            if ((unit < u'0' || unit > maximum) && unit != u'_' &&
                !(hexadecimal &&
                  ((unit >= u'a' && unit <= u'f') || (unit >= u'A' && unit <= u'F')))) {
                break;
            }
            ++at;
        }
        return at;
    };
    if (text[start] == u'0' && text.size() - start > 2) {
        switch (text[start + 1]) {
        case u'x':
        case u'X': return scanDigits(start + 2, u'9', true);
        case u'o':
        case u'O': return scanDigits(start + 2, u'7');
        case u'b':
        case u'B': return scanDigits(start + 2, u'1');
        }
    }
    auto end = scanDigits(start, u'9');
    if (end < text.size() && text[end] == u'.') {
        end = scanDigits(end + 1, u'9');
    }
    if (end < text.size() && (text[end] == u'e' || text[end] == u'E')) {
        auto exponent = end + 1;
        if (exponent < text.size() && (text[exponent] == u'+' || text[exponent] == u'-')) {
            ++exponent;
        }
        if (exponent < text.size() && IsDigit(text[exponent])) {
            end = scanDigits(exponent, u'9');
        }
    }
    return end;
}

}

/**
 * @brief Install the source editor's default format and large-document capacity.
 */
SublimeEditor::SublimeEditor() {
    static_cast<void>(SetMultiline(true));
    TextField::SetAttribute(kMaxLengthAttribute, kDocumentLengthLimit);
    TextField::SetAttribute(kFontFamilyAttribute, kMonospace);
    TextField::SetAttribute(kFontSizeAttribute, kDefaultFontSize);
    TextField::SetAttribute(kVerticalScrollbarAttribute, kTrue);
    SublimeEditorTheme::ApplyDefaults(*this);
}

/**
 * @brief Parse source editing, gutter and syntax configuration.
 * @param name Declarative attribute name.
 * @param value UTF-8 attribute value.
 * @return True when the attribute is valid and applied.
 */
bool SublimeEditor::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kLanguageAttribute) {
        constexpr std::pair<std::string_view, Language> kLanguages[]{
            { kPlain,  Language::PLAIN},
            {  kJson,   Language::JSON},
            {   kCpp,    Language::CPP},
            {kCustom, Language::CUSTOM},
        };
        const auto match = std::ranges::find_if(
            kLanguages, [value](const auto& entry) { return entry.first == value; });
        if (match == std::end(kLanguages)) {
            return false;
        }
        if (language_ != match->second) {
            language_ = match->second;
            InvalidateTextPresentation();
        }
        return true;
    }
    if (name.starts_with(kSyntaxPrefix) || name == kKeywordColorsAttribute) {
        return SetSyntaxAttribute(name, value);
    }
    if (name == kTabWidthAttribute) {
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
    if (name == kLineNumbersAttribute || name == kTabIndentsAttribute ||
        name == kMultilineAttribute) {
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        if (name == kMultilineAttribute) {
            return *enabled && SetMultiline(true);
        }
        if (name == kLineNumbersAttribute) {
            SetLineNumbersVisible(*enabled);
        } else {
            tab_indents_ = *enabled;
        }
        return true;
    }
    if (name == kInputTypeAttribute) {
        return value == kText && SetInputType(InputType::TEXT);
    }
    if (name == kGutterColorAttribute || name == kGutterBackgroundAttribute) {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        (name == kGutterColorAttribute ? gutter_color_ : gutter_background_) = *color;
        Invalidate();
        return true;
    }
    constexpr std::pair<std::string_view, SkColor SublimeEditor::*> kTokenColors[]{
        {  kStringColorAttribute,   &SublimeEditor::string_color_},
        {  kNumberColorAttribute,   &SublimeEditor::number_color_},
        { kLiteralColorAttribute,  &SublimeEditor::literal_color_},
        { kKeywordColorAttribute,  &SublimeEditor::keyword_color_},
        {    kTypeColorAttribute,     &SublimeEditor::type_color_},
        {kFunctionColorAttribute, &SublimeEditor::function_color_},
        { kCommentColorAttribute,  &SublimeEditor::comment_color_},
    };
    for (const auto& [attribute, target] : kTokenColors) {
        if (name == attribute) {
            const auto color = Detail::ParseColor(value);
            if (!color) {
                return false;
            }
            if (this->*target != *color) {
                this->*target = *color;
                if (language_ != Language::PLAIN) {
                    InvalidateTextPresentation();
                }
            }
            return true;
        }
    }
    return TextField::SetAttribute(name, value);
}

/**
 * @brief Check the same whole-word syntax rules used during tokenization.
 * @param word Keyword from a user palette or a source language profile.
 * @return True if the word starts with an identifier character and has no separators.
 */
bool SublimeEditor::IsSyntaxKeyword(std::u16string_view word) noexcept {
    return !word.empty() && !IsDigit(word.front()) && std::ranges::all_of(word, IsSourceWord);
}

/**
 * @brief Validate and apply external lexical rules without changing document state.
 * @param name Syntax attribute or exact keyword override.
 * @param value Borrowed UTF-8 attribute value.
 * @return True when the attribute is valid and applied.
 */
bool SublimeEditor::SetSyntaxAttribute(std::string_view name, std::string_view value) {
    const auto update = [this](auto& current, auto next, bool active) {
        if (current != next) {
            current = std::move(next);
            if (active) {
                InvalidateTextPresentation();
            }
        }
        return true;
    };
    if (name == kKeywordColorsAttribute) {
        decltype(keyword_colors_) colors;
        if (!VisitSyntaxEntries(value, [&](std::string_view entry) {
                const auto equal = entry.find('=');
                if (equal == entry.npos || equal == 0) {
                    return false;
                }
                auto       word  = Detail::ToUtf16(entry.substr(0, equal));
                const auto color = Detail::ParseColor(entry.substr(equal + 1));
                return IsSyntaxKeyword(word) && color &&
                       colors.try_emplace(std::move(word), *color).second;
            })) {
            return false;
        }
        const auto active = language_ == Language::CPP || language_ == Language::CUSTOM;
        return update(keyword_colors_, std::move(colors), active);
    }
    const auto active = language_ == Language::CUSTOM;
    if (name == kSyntaxFunctionsAttribute) {
        const auto enabled = Detail::ParseBoolean(value);
        return enabled && update(syntax_functions_, *enabled, active);
    }
    if (name == kSyntaxQuotesAttribute) {
        if (value.find_first_not_of(kSupportedStringQuotes) != value.npos) {
            return false;
        }
        return update(syntax_quotes_, Detail::ToUtf16(value), active);
    }
    constexpr std::pair<std::string_view, std::vector<std::u16string> SublimeEditor::*> kLists[]{
        {    kSyntaxKeywordsAttribute,      &SublimeEditor::syntax_keywords_},
        {       kSyntaxTypesAttribute,         &SublimeEditor::syntax_types_},
        {    kSyntaxLiteralsAttribute,      &SublimeEditor::syntax_literals_},
        {kSyntaxLineCommentsAttribute, &SublimeEditor::syntax_line_comments_},
    };
    for (const auto& [attribute, target] : kLists) {
        if (name != attribute) {
            continue;
        }
        const bool                  comments = target == &SublimeEditor::syntax_line_comments_;
        std::vector<std::u16string> entries;
        if (!VisitSyntaxEntries(value, [&](std::string_view entry) {
                auto word = Detail::ToUtf16(entry);
                if (comments ? word.empty() || IsSourceWord(word.front()) ||
                                   word.find_first_of(kLineBreaks) != word.npos
                             : !IsSyntaxKeyword(word)) {
                    return false;
                }
                entries.push_back(std::move(word));
                return true;
            })) {
            return false;
        }
        std::ranges::sort(entries);
        entries.erase(std::unique(entries.begin(), entries.end()), entries.end());
        return update(this->*target, std::move(entries), active);
    }
    return false;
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

    const std::u16string_view source(text);
    auto                      plainStart = std::size_t{0};
    const auto                append     = [&](std::size_t start, std::size_t end, SkColor color) {
        if (color == style.getColor()) {
            return;
        }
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
    const auto keywordColor = [&](std::size_t start, std::size_t end) {
        const auto override = keyword_colors_.find(source.substr(start, end - start));
        return override == keyword_colors_.end() ? keyword_color_ : override->second;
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
                append(
                    start,
                    end,
                    token == Detail::CppToken::KEYWORD && !keyword_colors_.empty()
                        ? keywordColor(start, end)
                        : colors[static_cast<std::size_t>(token)]);
            });
    } else if (language_ == Language::CUSTOM) {
        for (auto start = std::size_t{0}; start < source.size();) {
            const auto unit    = source[start];
            const bool comment = std::ranges::any_of(
                syntax_line_comments_,
                [&](const auto& prefix) { return source.substr(start).starts_with(prefix); });
            auto end = start + 1;
            if (comment) {
                end = std::min(source.find_first_of(kLineBreaks, start), source.size());
                append(start, end, comment_color_);
            } else if (syntax_quotes_.find(unit) != syntax_quotes_.npos) {
                end = ScanString(source, start);
                append(start, end, string_color_);
            } else if (
                IsDigit(unit) || (unit == u'.' && end < source.size() && IsDigit(source[end]))) {
                end = ScanSourceNumber(source, start);
                append(start, end, number_color_);
            } else if (IsSourceWord(unit)) {
                while (end < source.size() && IsSourceWord(source[end])) {
                    ++end;
                }
                const auto word = source.substr(start, end - start);
                if (std::ranges::binary_search(syntax_keywords_, word, std::less<>{})) {
                    append(start, end, keywordColor(start, end));
                } else if (std::ranges::binary_search(syntax_types_, word, std::less<>{})) {
                    append(start, end, type_color_);
                } else if (std::ranges::binary_search(syntax_literals_, word, std::less<>{})) {
                    append(start, end, literal_color_);
                } else if (syntax_functions_) {
                    const auto next = source.find_first_not_of(kHorizontalWhitespace, end);
                    if (next < source.size() && source[next] == u'(') {
                        append(start, end, function_color_);
                    }
                }
            }
            start = end;
        }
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
                text.compare(start, 4, kUtf16True) == 0 || text.compare(start, 4, kNull) == 0) {
                end = start + 4;
            } else if (text.compare(start, 5, kFalse) == 0) {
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
        /*
         * Keep the hard-line boundaries available even while the gutter is hidden.
         */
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

    /*
     * Retain the line containing the preceding unit to catch CRLF joins or splits.
     */
    const auto line      = LineAt(offset - (offset > 0));
    const auto first     = line_starts_[line];
    const auto suffix    = std::ranges::upper_bound(line_starts_, offset + erased);
    const bool hasSuffix = suffix != line_starts_.end();
    const auto oldEnd    = hasSuffix ? *suffix : text.size() - inserted + erased;
    const auto newEnd    = oldEnd - erased + inserted;

    /*
     * The first unchanged line start is included in the local scan.
     */
    const auto after = static_cast<std::size_t>(suffix - line_starts_.begin()) + hasSuffix;
    try {
        if (language_ == Language::CPP && syntax_revision_ == revision - 1 &&
            Detail::UpdateCppContinuations(text, first, oldEnd, newEnd, cpp_continuations_)) {
            syntax_revision_ = revision;
        }
        Common::SmallVector<std::size_t, 8> replacement;
        AppendLineStarts(text, first, newEnd, replacement);
        const auto begin    = line + 1;
        const auto retained = std::min(after - begin, replacement.size());
        if (erased != inserted) {
            for (auto next = line_starts_.begin() + after; next != line_starts_.end(); ++next) {
                *next = *next - erased + inserted;
            }
        }

        /*
         * Most keystrokes replace the same number of starts. Keep that suffix in place.
         */
        const auto slot = line_starts_.begin() + begin;
        std::copy_n(replacement.begin(), retained, slot);
        if (replacement.size() > retained) {
            line_starts_.insert(slot + retained, replacement.begin() + retained, replacement.end());
        } else if (after - begin > retained) {
            line_starts_.erase(slot + retained, line_starts_.begin() + after);
        }
        line_revision_ = revision;
    } catch (const std::bad_alloc&) {
        /*
         * The committed edit has already succeeded. Rebuild the derived indexes on demand.
         */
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
    edit.text_        = kNewline;
    edit.text_.append(text.substr(start, end - start));
    return TextField::OnTextInput(edit);
}

}
