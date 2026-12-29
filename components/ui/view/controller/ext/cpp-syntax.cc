/**
 * @file cpp-syntax.cc
 * @brief Finds C++ highlighting spans without parsing types or constructing a syntax tree.
 */

#include "cpp-syntax.h"

#include <algorithm>
#include <iterator>
#include <optional>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char16_t kLineCommentMarker[]          = u"//";
constexpr char16_t kBlockCommentEnd[]            = u"*/";
constexpr char16_t kWideLiteralPrefix[]          = u"L";
constexpr char16_t kUtf16LiteralPrefix[]         = u"u";
constexpr char16_t kUtf32LiteralPrefix[]         = u"U";
constexpr char16_t kUtf8LiteralPrefix[]          = u"u8";
constexpr char16_t kRawDelimiterStopCharacters[] = u"( )\\\t\r\n\u2028\u2029";
constexpr char16_t kClosingParenthesis[]         = u")";
constexpr char16_t kTrueLiteral[]                = u"true";
constexpr char16_t kFalseLiteral[]               = u"false";
constexpr char16_t kNullptrLiteral[]             = u"nullptr";
constexpr char16_t kDelimitedTokenStarts[]       = u"\"'/";
constexpr char16_t kHorizontalWhitespace[]       = u" \t";
constexpr char16_t kInclude[]                    = u"include";
constexpr char16_t kHeaderNameStops[]            = u">\r\n";
constexpr char16_t kExponentMarkers[]            = u"eEpP";

/**
 * @brief Built-in type names recognized by the C++ lexer.
 */
constexpr std::u16string_view kTypes[]{
    u"auto",
    u"bool",
    u"char",
    u"char16_t",
    u"char32_t",
    u"char8_t",
    u"double",
    u"float",
    u"int",
    u"long",
    u"short",
    u"signed",
    u"unsigned",
    u"void",
    u"wchar_t"};

/**
 * @brief Reserved C++ words in lexical order for binary search.
 */
constexpr std::u16string_view kKeywords[]{
    u"alignas",
    u"alignof",
    u"and",
    u"and_eq",
    u"asm",
    u"bitand",
    u"bitor",
    u"break",
    u"case",
    u"catch",
    u"class",
    u"co_await",
    u"co_return",
    u"co_yield",
    u"compl",
    u"concept",
    u"const",
    u"const_cast",
    u"consteval",
    u"constexpr",
    u"constinit",
    u"continue",
    u"decltype",
    u"default",
    u"delete",
    u"do",
    u"dynamic_cast",
    u"else",
    u"enum",
    u"explicit",
    u"export",
    u"extern",
    u"for",
    u"friend",
    u"goto",
    u"if",
    u"import",
    u"inline",
    u"module",
    u"mutable",
    u"namespace",
    u"new",
    u"noexcept",
    u"not",
    u"not_eq",
    u"operator",
    u"or",
    u"or_eq",
    u"private",
    u"protected",
    u"public",
    u"register",
    u"reinterpret_cast",
    u"requires",
    u"return",
    u"sizeof",
    u"static",
    u"static_assert",
    u"static_cast",
    u"struct",
    u"switch",
    u"template",
    u"this",
    u"thread_local",
    u"throw",
    u"try",
    u"typedef",
    u"typeid",
    u"typename",
    u"union",
    u"using",
    u"virtual",
    u"volatile",
    u"while",
    u"xor",
    u"xor_eq"};

/**
 * @brief Physical line boundaries recognized by the editor.
 */
constexpr std::u16string_view kBreaks = u"\r\n\u2028\u2029";

/**
 * @brief Find ASCII digits used by preprocessing numbers.
 * @param ch UTF-16 code unit to test.
 * @return True for an ASCII number.
 */
bool IsDigit(char16_t ch) noexcept {
    return ch >= u'0' && ch <= u'9';
}

/**
 * @brief Recognize identifier code units, retaining non-ASCII identifiers as complete words.
 * @param ch UTF-16 code unit to test.
 * @return True for an identifier character or digit.
 */
bool IsIdentifier(char16_t ch) noexcept {
    return (ch >= u'a' && ch <= u'z') || (ch >= u'A' && ch <= u'Z') || ch == u'_' || IsDigit(ch) ||
           (ch >= 128 && kBreaks.find(ch) == std::u16string_view::npos);
}

/**
 * @brief Locate the end of a delimited token from its opening or inherited state.
 * @param text Source segment.
 * @param start Offset after the opening delimiter.
 * @param delimiter A closing delimiter, or "//" for an escaped line comment.
 * @return Exclusive token end within this source segment.
 */
std::size_t FindDelimitedEnd(
    std::u16string_view text,
    std::size_t         start,
    std::u16string_view delimiter) noexcept {
    if (delimiter.size() > 1 && delimiter != kLineCommentMarker) {
        const auto end = text.find(delimiter, start);
        return end == std::u16string_view::npos ? text.size() : end + delimiter.size();
    }

    const bool lineComment = delimiter == kLineCommentMarker;
    while (start < text.size()) {
        const auto ch = text[start];
        if (ch == u'\\' && start + 1 < text.size()) {
            const auto next = text[start + 1];
            if (!lineComment || kBreaks.find(next) != std::u16string_view::npos) {
                start +=
                    next == u'\r' && start + 2 < text.size() && text[start + 2] == u'\n' ? 3 : 2;
                continue;
            }
        }
        if (kBreaks.find(ch) != std::u16string_view::npos) {
            return start;
        }
        if (!lineComment && ch == delimiter.front()) {
            return start + 1;
        }
        ++start;
    }
    return text.size();
}

/**
 * @brief Recognize a comment, quoted literal or raw string at a potential opening code unit.
 * @param text Source segment.
 * @param start Position of a quote, apostrophe or slash.
 * @param closing Output closing delimiter, empty for a non-delimiter.
 * @return Offset after the token, or start when no token opens here.
 */
std::size_t ReadDelimited(std::u16string_view text, std::size_t start, std::u16string& closing) {
    closing.clear();
    const auto  ch   = text[start];
    std::size_t from = start + 1;
    if (ch == u'/' && from < text.size() && (text[from] == u'/' || text[from] == u'*')) {
        closing = text[from++] == u'/' ? kLineCommentMarker : kBlockCommentEnd;
    } else if (ch == u'"' || ch == u'\'') {
        if (ch == u'\'' && start > 0 && IsIdentifier(text[start - 1])) {
            auto word = start;
            while (word > 0 && IsIdentifier(text[word - 1])) {
                --word;
            }
            const auto prefix = text.substr(word, start - word);
            if (prefix != kWideLiteralPrefix && prefix != kUtf16LiteralPrefix &&
                prefix != kUtf32LiteralPrefix && prefix != kUtf8LiteralPrefix) {
                return start;
            }
        }
        if (ch == u'"' && start > 0 && text[start - 1] == u'R') {
            const auto candidate = text.substr(from, 17);
            const auto open      = candidate.find_first_of(kRawDelimiterStopCharacters);
            if (open != std::u16string_view::npos && candidate[open] == u'(') {
                closing = kClosingParenthesis;
                closing.append(candidate.substr(0, open));
                closing += u'"';
                from += open + 1;
            }
        }
        if (closing.empty()) {
            closing.assign(1, ch);
        }
    } else {
        return start;
    }
    return FindDelimitedEnd(text, from, closing);
}

/**
 * @brief Pick a syntax color for a C++ identifier.
 * @param word Entire borrowed identifier.
 * @param followedByParen True when the next significant character is a left parenthesis.
 * @return Syntax role, or no value for a plain identifier.
 */
std::optional<CppToken> ClassifyWord(std::u16string_view word, bool followedByParen) noexcept {
    if (std::ranges::binary_search(kTypes, word)) {
        return CppToken::TYPE;
    }
    if (std::ranges::binary_search(kKeywords, word)) {
        return CppToken::KEYWORD;
    }
    if (word == kTrueLiteral || word == kFalseLiteral || word == kNullptrLiteral) {
        return CppToken::NUMBER;
    }
    return followedByParen ? std::optional(CppToken::FUNCTION) : std::nullopt;
}

/**
 * @brief Identify a directive marker preceded only by indentation on its physical line.
 * @param text Source segment containing the marker.
 * @param start Offset of the hash character.
 * @return True when it introduces a preprocessor directive.
 */
bool IsDirectiveStart(std::u16string_view text, std::size_t start) noexcept {
    while (start > 0 && (text[start - 1] == u' ' || text[start - 1] == u'\t')) {
        --start;
    }
    return start == 0 || kBreaks.find(text[start - 1]) != std::u16string_view::npos;
}

/**
 * @brief Scan complete delimited tokens beginning within a bounded region.
 * @param text Full source, used to check the lexical state at the right boundary.
 * @param first Starting offset outside a delimited token.
 * @param last End of the region to replace.
 * @param spans Destination for new continuations in source order.
 * @return True when all tokens in the region end at or before last.
 */
bool AppendCppContinuations(
    std::u16string_view           text,
    std::size_t                   first,
    std::size_t                   last,
    std::vector<CppContinuation>& spans) {
    const auto     region = text.substr(0, last);
    std::u16string closing;
    for (auto start = region.find_first_of(kDelimitedTokenStarts, first);
         start != std::u16string_view::npos;) {
        const auto end = ReadDelimited(text, start, closing);
        if (end > last) {
            return false;
        }
        if (end > start &&
            region.substr(start, end - start).find_first_of(kBreaks) != std::u16string_view::npos) {
            spans.push_back({start, end, closing});
        }
        start = region.find_first_of(kDelimitedTokenStarts, std::max(end, start + 1));
    }
    return true;
}

}

/**
 * @brief Record only source constructs that can span independently laid-out blocks.
 * @param text Committed UTF-16 source.
 * @param spans Output retaining its allocated capacity between edits.
 */
void IndexCppContinuations(std::u16string_view text, std::vector<CppContinuation>& spans) {
    spans.clear();
    static_cast<void>(AppendCppContinuations(text, 0, text.size(), spans));
}

/**
 * @brief Replace continuation spans between ordinary source boundaries.
 * @param text Committed source after the change.
 * @param first Physical line start in the unchanged prefix.
 * @param oldEnd Physical line start or document end in the previous source.
 * @param newEnd Matching boundary in the edited source.
 * @param spans Continuations of the previous source, updated on success.
 * @return True when scanning the changed region is sufficient to preserve the full index.
 */
bool UpdateCppContinuations(
    std::u16string_view           text,
    std::size_t                   first,
    std::size_t                   oldEnd,
    std::size_t                   newEnd,
    std::vector<CppContinuation>& spans) {
    const auto begin = std::ranges::lower_bound(spans, first, {}, &CppContinuation::first_);
    const auto end   = std::ranges::lower_bound(spans, oldEnd, {}, &CppContinuation::first_);
    if ((begin != spans.begin() && std::prev(begin)->last_ > first) ||
        (end != spans.begin() && std::prev(end)->last_ > oldEnd)) {
        /*
         * Restarting or resuming in the middle of a token needs the full lexical context.
         */
        return false;
    }

    std::vector<CppContinuation> replacement;
    if (!AppendCppContinuations(text, first, newEnd, replacement)) {
        return false;
    }
    const auto beginIndex = begin - spans.begin();
    const auto endIndex   = end - spans.begin();
    spans.reserve(spans.size() - (endIndex - beginIndex) + replacement.size());
    for (auto next = spans.begin() + endIndex; next != spans.end(); ++next) {
        next->first_ = next->first_ - oldEnd + newEnd;
        next->last_  = next->last_ - oldEnd + newEnd;
    }
    const auto insertion = spans.erase(spans.begin() + beginIndex, spans.begin() + endIndex);
    spans.insert(
        insertion,
        std::make_move_iterator(replacement.begin()),
        std::make_move_iterator(replacement.end()));
    return true;
}

/**
 * @brief Color the visible source region with its inherited comment or string state.
 * @param text UTF-16 source segment.
 * @param context Closing delimiter active at the start of the block, or empty.
 * @param visit Receives nonoverlapping syntax spans in source order.
 */
void VisitCppTokens(
    std::u16string_view                                            text,
    std::u16string_view                                            context,
    const std::function<void(std::size_t, std::size_t, CppToken)>& visit) {
    auto start = std::size_t{0};
    if (!context.empty()) {
        start = FindDelimitedEnd(text, 0, context);
        if (start != 0) {
            visit(
                0,
                start,
                context == kBlockCommentEnd || context == kLineCommentMarker ? CppToken::COMMENT
                                                                             : CppToken::STRING);
        }
    }

    std::u16string closing;
    while (start < text.size()) {
        const auto ch  = text[start];
        const auto end = (ch == u'\"' || ch == u'\'' || ch == u'/')
                             ? ReadDelimited(text, start, closing)
                             : start;
        if (end > start) {
            visit(start, end, ch == u'/' ? CppToken::COMMENT : CppToken::STRING);
            start = end;
        } else if (ch == u'#' && IsDirectiveStart(text, start)) {
            const auto first = text.find_first_not_of(kHorizontalWhitespace, start + 1);
            auto       next  = first == std::u16string_view::npos ? start + 1 : first;
            while (next < text.size() && IsIdentifier(text[next])) {
                ++next;
            }
            visit(start, next, CppToken::KEYWORD);
            if (first < next && text.substr(first, next - first) == kInclude) {
                const auto header = text.find_first_not_of(kHorizontalWhitespace, next);
                if (header < text.size() && text[header] == u'<') {
                    const auto close = text.find_first_of(kHeaderNameStops, header + 1);
                    if (close < text.size() && text[close] == u'>') {
                        visit(header, close + 1, CppToken::STRING);
                        next = close + 1;
                    }
                }
            }
            start = next;
        } else if (
            IsDigit(ch) || (ch == u'.' && start + 1 < text.size() && IsDigit(text[start + 1]))) {
            auto next = start + 1;
            while (next < text.size()) {
                const auto c        = text[next];
                const bool exponent = (c == u'+' || c == u'-') &&
                                      std::u16string_view(kExponentMarkers).find(text[next - 1]) !=
                                          std::u16string_view::npos;
                if (!IsIdentifier(c) && c != u'.' && c != u'\'' && !exponent) {
                    break;
                }
                ++next;
            }
            visit(start, next, CppToken::NUMBER);
            start = next;
        } else if (IsIdentifier(ch)) {
            auto next = start + 1;
            while (next < text.size() && IsIdentifier(text[next])) {
                ++next;
            }
            const auto significant = text.find_first_not_of(kHorizontalWhitespace, next);
            const auto token       = ClassifyWord(
                text.substr(start, next - start),
                significant < text.size() && text[significant] == u'(');
            if (token) {
                visit(start, next, *token);
            }
            start = next;
        } else {
            ++start;
        }
    }
}

}
