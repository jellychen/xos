/**
 * @file markdown-inline.cc
 * @brief Tokenizes inline Markdown and resolves nested delimiters before emitting rich text.
 */

#include "markdown-inline.h"

#include "common/strings/ascii.h"
#include "common/strings/utf8.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <vector>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kWhitespace[]                  = " \t\n\r";
constexpr char kEmailLocalPunctuation[]       = ".!#$%&'*+-/=?^_\x60{|}~";
constexpr char kHtmlCommentStart[]            = "!--";
constexpr char kHtmlCommentEnd[]              = "-->";
constexpr char kCdataStart[]                  = "![CDATA[";
constexpr char kCdataEnd[]                    = "]]>";
constexpr char kProcessingInstructionEnd[]    = "?>";
constexpr char kGreaterThanSign[]             = ">";
constexpr char kHtmlAngleStops[]              = "<\r\n";
constexpr char kSingleQuotedHtmlStops[]       = "'<\r\n";
constexpr char kDoubleQuotedHtmlStops[]       = "\"<\r\n";
constexpr char kSchemeSeparator[]             = "://";
constexpr char kWwwPrefix[]                   = "www.";
constexpr char kInlineDelimiters[]            = "*_~[<\x60\n";
constexpr char kHorizontalWhitespace[]        = " \t";
constexpr char kLinkLabelBrackets[]           = "[]";
constexpr char kAutolinkStops[]               = "<> \t\r\n";
constexpr char kBareLinkLeadingPunctuation[]  = "(*_~[";
constexpr char kHttpsPrefix[]                 = "https://";
constexpr char kHttpPrefix[]                  = "http://";
constexpr char kUrlAuthorityStops[]           = "/?# \t\r\n<>()";
constexpr char kBareLinkBrackets[]            = "[]{}";
constexpr char kBareLinkTrailingPunctuation[] = "?!.,:*_~";
constexpr char kEscapeScanCharacters[]        = "\\&\0";
constexpr char kMailtoPrefix[]                = "mailto:";
constexpr char kEmptyText[]                   = "";
constexpr char kLinkTitleOpeners[]            = "'\"(";

/**
 * @brief Classify the ASCII punctuation used by backslash escapes and delimiter runs.
 * @param byte Candidate byte.
 * @return True for an ASCII punctuation byte.
 */
bool IsPunctuation(char byte) noexcept {
    return (byte >= '!' && byte <= '/') || (byte >= ':' && byte <= '@') ||
           (byte >= '[' && byte <= '\x60') || (byte >= '{' && byte <= '~');
}

/**
 * @brief Read a complete scalar immediately beside a delimiter without allocating.
 * @param source Original UTF-8 buffer.
 * @param position Position directly before or after the delimiter.
 * @param before True to inspect the character ending at position.
 * @return Neighboring Unicode scalar, or ASCII space at a block boundary.
 */
char32_t Neighbor(std::string_view source, std::size_t position, bool before) noexcept {
    if (before) {
        if (position == 0) {
            return U' ';
        }
        --position;
        while (position > 0 && (static_cast<unsigned char>(source[position]) & 0xc0u) == 0x80u) {
            --position;
        }
    }
    if (position >= source.size()) {
        return U' ';
    }
    const auto lead = static_cast<unsigned char>(source[position]);
    if (lead < 0x80) {
        return lead;
    }
    const auto count  = lead < 0xe0 ? 2u : lead < 0xf0 ? 3u : 4u;
    auto       scalar = static_cast<char32_t>(lead & (0x7fu >> count));
    for (unsigned index = 1; index < count && position + index < source.size(); ++index) {
        scalar = (scalar << 6) | (static_cast<unsigned char>(source[position + index]) & 0x3fu);
    }
    return scalar;
}

/**
 * @brief Recognize the Unicode whitespace classes used for Markdown flanking.
 * @param scalar Source character adjacent to inline punctuation.
 * @return True for ASCII whitespace and Unicode space separators.
 */
bool IsSpace(char32_t scalar) noexcept {
    return (scalar < 0x80 && Common::IsAsciiWhitespace(static_cast<char>(scalar))) ||
           scalar == 0x00a0 || scalar == 0x1680 || (scalar >= 0x2000 && scalar <= 0x200a) ||
           scalar == 0x202f || scalar == 0x205f || scalar == 0x3000;
}

/**
 * @brief Classify punctuation in ASCII and the Unicode punctuation ranges.
 * @param scalar Character adjacent to an inline delimiter.
 * @return True for punctuation that affects flanking.
 */
bool IsPunctuationScalar(char32_t scalar) noexcept {
    if (scalar < 0x80) {
        return IsPunctuation(static_cast<char>(scalar));
    }
    constexpr std::pair<char32_t, char32_t> kPunctuation[]{
#include "markdown-punctuation.inc"
    };
    const auto found = std::ranges::lower_bound(
        kPunctuation, scalar, {}, [](const auto& range) { return range.second; });
    return found != std::end(kPunctuation) && found->first <= scalar;
}

/**
 * @brief Locate the end of a reference label, skipping escaped brackets.
 * @param source Source beginning with a bracket.
 * @return End offset, or npos for a malformed or oversized reference label.
 */
std::size_t ReferenceEnd(std::string_view source) noexcept {
    const auto limit = std::min<std::size_t>(source.size(), 1001);
    for (std::size_t index = 1; index < limit; ++index) {
        if (source[index] == '[') {
            return std::string_view::npos;
        }
        if (source[index] == ']') {
            return index;
        }
        if (source[index] == '\\' && index + 1 < limit && IsPunctuation(source[index + 1])) {
            ++index;
        }
    }
    return std::string_view::npos;
}

/**
 * @brief Resolve optional destination and title inside a pair of link parentheses.
 * @param source Text beginning with the opening parenthesis.
 * @return Borrowed destination and complete consumed range.
 */
std::optional<std::pair<std::string_view, std::size_t>> ReadInlineTarget(std::string_view source) {
    auto       remaining = source.substr(1);
    const auto trimLeft  = [](std::string_view text) {
        const auto first = text.find_first_not_of(kWhitespace);
        return first == std::string_view::npos ? text.substr(text.size()) : text.substr(first);
    };
    remaining = trimLeft(remaining);
    if (remaining.starts_with(')')) {
        return std::pair(std::string_view{}, source.size() - remaining.size() + 1);
    }
    const auto target = ReadMarkdownDestination(remaining);
    if (!target) {
        return {};
    }
    remaining.remove_prefix(target->second);
    const auto suffix = trimLeft(remaining);
    if (suffix.starts_with(')')) {
        return std::pair(target->first, source.size() - suffix.size() + 1);
    }
    if (suffix.size() == remaining.size()) {
        return {};
    }
    const auto title = ReadMarkdownLinkTitle(suffix);
    if (!title) {
        return {};
    }
    remaining = trimLeft(suffix.substr(*title));
    return remaining.starts_with(')')
               ? std::optional(std::pair(target->first, source.size() - remaining.size() + 1))
               : std::nullopt;
}

/**
 * @brief Validate the basic email syntax allowed in an inline autolink.
 * @param text Candidate address without angle brackets.
 * @return True if both sides of the at symbol form an email address.
 */
bool IsEmail(std::string_view text) noexcept {
    const auto at = text.find('@');
    if (at == 0 || at == std::string_view::npos || at + 1 == text.size()) {
        return false;
    }
    const auto                        local  = text.substr(0, at);
    const auto                        domain = text.substr(at + 1);
    static constexpr std::string_view kLocal = kEmailLocalPunctuation;
    return std::ranges::all_of(
               local,
               [](char byte) {
                   return Common::IsAsciiAlnum(std::string_view(&byte, 1)) ||
                          kLocal.find(byte) != std::string_view::npos;
               }) &&
           std::ranges::all_of(
               domain,
               [](char byte) {
                   return Common::IsAsciiAlnum(std::string_view(&byte, 1)) || byte == '-' ||
                          byte == '.';
               }) &&
           Common::IsAsciiAlnum(domain.substr(0, 1)) &&
           Common::IsAsciiAlnum(domain.substr(domain.size() - 1));
}

/**
 * @brief Recognize a scheme in a CommonMark angle-bracketed autolink.
 * @param text Candidate URI without brackets.
 * @return True when a syntactically valid scheme and colon precede the destination.
 */
bool HasScheme(std::string_view text) noexcept {
    const auto colon = text.find(':');
    return colon >= 2 && colon <= 32 && Common::IsAsciiAlpha(text.substr(0, 1)) &&
           std::ranges::all_of(text.substr(1, colon - 1), [](char byte) {
               return Common::IsAsciiAlnum(std::string_view(&byte, 1)) || byte == '+' ||
                      byte == '.' || byte == '-';
           });
}

/**
 * @brief Read one inert HTML tag, comment or declaration within the current physical line.
 * @param text Source starting immediately after the opening angle bracket.
 * @return Consumed bytes including the closing delimiter, or zero for unfinished syntax.
 */
std::size_t ReadHtmlAngle(std::string_view text) noexcept {
    if (text.starts_with('!') || text.starts_with('?')) {
        const auto terminator =
            text.starts_with(kHtmlCommentStart) ? std::string_view(kHtmlCommentEnd)
            : text.starts_with(kCdataStart)     ? std::string_view(kCdataEnd)
            : text.starts_with('?')             ? std::string_view(kProcessingInstructionEnd)
                                                : std::string_view(kGreaterThanSign);
        const auto boundary = text.find_first_of(kHtmlAngleStops);
        const auto end      = text.substr(0, boundary).find(terminator);
        return end == std::string_view::npos ? 0 : end + terminator.size();
    }

    const bool  closing = text.starts_with('/');
    std::size_t index   = closing ? 1 : 0;
    if (!Common::IsAsciiAlpha(text.substr(index, 1))) {
        return 0;
    }
    do {
        ++index;
    } while (index < text.size() &&
             (text[index] == '-' || Common::IsAsciiAlnum(text.substr(index, 1))));

    if (index < text.size() && text[index] != '>' && text[index] != '/' && text[index] != ' ' &&
        text[index] != '\t') {
        return 0;
    }
    for (; index < text.size(); ++index) {
        const auto byte = text[index];
        if (byte == '>') {
            return index + 1;
        }
        if (byte == '<' || byte == '\r' || byte == '\n' ||
            (closing && byte != ' ' && byte != '\t')) {
            return 0;
        }
        if (byte == '\'' || byte == '"') {
            const auto quoted = text.substr(index + 1);
            const auto end    = quoted.find_first_of(
                byte == '\'' ? kSingleQuotedHtmlStops : kDoubleQuotedHtmlStops);
            if (end == std::string_view::npos || quoted[end] != byte) {
                return 0;
            }
            index += end + 1;
        }
    }
    return 0;
}

/**
 * @brief Retain inline tokens while folding emphasis pairs and later emitting the DOM-free runs.
 */
class InlineParser final {
public:

    /**
     * @brief Use one immutable document reference table for the current inline block.
     * @param source Borrowed inline source.
     * @param references Definitions collected before the inline pass.
     * @param sink Visual event consumer.
     */
    InlineParser(
        std::string_view          source,
        const MarkdownReferences& references,
        MarkdownSyntaxSink&       sink)
        : source_(source), references_(references), sink_(sink) {
    }

    /**
     * @brief Tokenize and emit this inline block, with bounded nesting for recursive link labels.
     * @param depth Current number of enclosing link and image labels.
     * @param links True when links can be opened in this label or block.
     */
    void Parse(unsigned depth = 0, bool links = true) {
        const bool hasEmail = links && source_.find('@') != std::string_view::npos;
        const bool hasWeb   = links && (source_.find(kSchemeSeparator) != std::string_view::npos ||
                                      source_.find(kWwwPrefix) != std::string_view::npos);
        if (depth >= 32 || (!hasEmail && !hasWeb &&
                            source_.find_first_of(kInlineDelimiters) == std::string_view::npos)) {
            const auto last = source_.find_last_not_of(kHorizontalWhitespace);
            EmitText(
                last == std::string_view::npos ? std::string_view{} : source_.substr(0, last + 1));
            return;
        }
        if (links || source_.find('!') != std::string_view::npos) {
            last_target_close_ = source_.find_last_of(')');
        }
        if (source_.find('\x60') != std::string_view::npos ||
            ((last_target_close_ != std::string_view::npos || !references_.empty()) &&
             source_.find(']') != std::string_view::npos)) {
            IndexDelimiters();
        }
        Scan(links, hasEmail || hasWeb, hasEmail);
        ResolveMarks();
        Emit(depth, links);
    }

private:

    /**
     * @brief Kind of inline output deferred until delimiter matching is complete.
     */
    enum class Kind {
        /**
         * @brief Raw kind for the markdown inline.
         */
        RAW,

        /**
         * @brief Literal kind for the markdown inline.
         */
        LITERAL,

        /**
         * @brief Mark kind for the markdown inline.
         */
        MARK,

        /**
         * @brief Code kind for the markdown inline.
         */
        CODE,

        /**
         * @brief Link kind for the markdown inline.
         */
        LINK,

        /**
         * @brief Image kind for the markdown inline.
         */
        IMAGE,

        /**
         * @brief Uri kind for the markdown inline.
         */
        URI,

        /**
         * @brief Email kind for the markdown inline.
         */
        EMAIL,

        /**
         * @brief Web kind for the markdown inline.
         */
        WEB,

        /**
         * @brief Soft kind for the markdown inline.
         */
        SOFT,

        /**
         * @brief Hard kind for the markdown inline.
         */
        HARD
    };

    /**
     * @brief A borrowed source token and the optional pairing state of a delimiter run.
     */
    struct Token {
        /**
         * @brief Token payload role.
         */
        Kind kind_;

        /**
         * @brief Text, label, or unconsumed marker characters.
         */
        std::string_view value_;

        /**
         * @brief Borrowed destination of a link or image.
         */
        std::string_view destination_{};

        /**
         * @brief Original marker count used by the rule of three.
         */
        std::size_t marker_count_ = 0;

        /**
         * @brief Opening event stack, indexed from one.
         */
        std::size_t openings_ = 0;

        /**
         * @brief Closing event stack, indexed from one.
         */
        std::size_t closings_ = 0;

        /**
         * @brief Left-flanking marker can open a style.
         */
        bool opens_ = false;

        /**
         * @brief Right-flanking marker can close a style.
         */
        bool closes_ = false;
    };

    /**
     * @brief Index raw backtick ranges and pair brackets outside complete code spans.
     */
    void IndexDelimiters() {
        for (std::size_t index = 0; index < source_.size();) {
            if (source_[index] != '\x60') {
                ++index;
                continue;
            }
            const auto end = RunEnd(index);
            backticks_[end - index].push_back(index);
            index = end;
        }
        if (last_target_close_ == std::string_view::npos && references_.empty()) {
            return;
        }
        std::vector<std::size_t> open;
        for (std::size_t index = 0; index < source_.size(); ++index) {
            const char byte = source_[index];
            if (byte == '\\' && index + 1 < source_.size() && IsPunctuation(source_[index + 1])) {
                ++index;
            } else if (byte == '\x60') {
                const auto end   = RunEnd(index);
                const auto close = CodeEnd(index, end);
                index            = close ? *close + end - index - 1 : end - 1;
            } else if (byte == '<') {
                if (const auto angle = AngleAt(index, true)) {
                    index = angle->second - 1;
                }
            } else if (byte == '[') {
                open.push_back(brackets_.size());
                brackets_.emplace_back(index, std::string_view::npos);
            } else if (byte == ']' && !open.empty()) {
                brackets_[open.back()].second = index;
                open.pop_back();
            }
        }
    }

    /**
     * @brief Measure the full repeated marker at the specified offset.
     * @param first Start in the source.
     * @return Offset just after the run.
     */
    [[nodiscard]] std::size_t RunEnd(std::size_t first) const noexcept {
        const auto end = source_.find_first_not_of(source_[first], first);
        return end == std::string_view::npos ? source_.size() : end;
    }

    /**
     * @brief Find the next complete backtick sequence of matching length.
     * @param first Opening run start.
     * @param end Opening run end.
     * @return Closing run start, or absent for an unmatched opener.
     */
    [[nodiscard]] std::optional<std::size_t> CodeEnd(std::size_t first, std::size_t end) const {
        const auto runs = backticks_.find(end - first);
        if (runs == backticks_.end()) {
            return {};
        }
        const auto close = std::ranges::lower_bound(runs->second, end);
        return close == runs->second.end() ? std::nullopt : std::optional(*close);
    }

    /**
     * @brief Try an explicit, collapsed, or shortcut link at the current bracket.
     * @param bracket Position of the label opener.
     * @param image True for exclamation-prefixed syntax.
     * @return Token and offset after its complete source range, or no match.
     */
    [[nodiscard]] std::optional<std::pair<Token, std::size_t>> LinkAt(
        std::size_t bracket,
        bool        image) {
        while (next_bracket_ < brackets_.size() && brackets_[next_bracket_].first < bracket) {
            ++next_bracket_;
        }
        if (next_bracket_ == brackets_.size() || brackets_[next_bracket_].first != bracket) {
            return {};
        }
        const auto close = brackets_[next_bracket_++].second;
        if (close == std::string_view::npos) {
            return {};
        }
        const auto text      = source_.substr(bracket + 1, close - bracket - 1);
        const auto following = source_.substr(close + 1);
        const auto kind      = image ? Kind::IMAGE : Kind::LINK;
        if (last_target_close_ != std::string_view::npos && close < last_target_close_ &&
            following.starts_with('(')) {
            if (const auto target =
                    ReadInlineTarget(following.substr(0, last_target_close_ - close))) {
                return std::pair(Token{kind, text, target->first}, close + 1 + target->second);
            }
        }
        if (references_.empty()) {
            return {};
        }
        auto label  = text;
        auto offset = close + 1;
        if (following.starts_with('[')) {
            const auto end = ReferenceEnd(following);
            if (end == std::string_view::npos) {
                return {};
            }
            if (end > 1) {
                label = following.substr(1, end - 1);
            }
            offset += end + 1;
        }
        if (label.size() <= 999 &&
            label.find_first_of(kLinkLabelBrackets) == std::string_view::npos) {
            const auto reference = references_.find(NormalizeMarkdownReference(label));
            if (reference != references_.end()) {
                return std::pair(Token{kind, text, reference->second}, offset);
            }
        }
        return {};
    }

    /**
     * @brief Identify autolinks and isolate complete tags as literal display text.
     * @param position Opening angle bracket.
     * @param links True when autolinks are allowed in the current context.
     * @return Matched token and ending source offset.
     */
    [[nodiscard]] std::optional<std::pair<Token, std::size_t>> AngleAt(
        std::size_t position,
        bool        links) const {
        const auto suffix = source_.substr(position + 1);
        if (links) {
            const auto end = suffix.find_first_of(kAutolinkStops);
            if (end != std::string_view::npos && suffix[end] == '>') {
                const auto value = suffix.substr(0, end);
                if (HasScheme(value)) {
                    return std::pair(Token{Kind::URI, value}, position + end + 2);
                }
                if (IsEmail(value)) {
                    return std::pair(Token{Kind::EMAIL, value}, position + end + 2);
                }
            }
        }
        if (const auto length = ReadHtmlAngle(suffix)) {
            return std::pair(
                Token{Kind::LITERAL, source_.substr(position, length + 1)}, position + length + 1);
        }
        return {};
    }

    /**
     * @brief Find a GFM bare website or email at a word boundary.
     * @param position Beginning of a possible URL or address.
     * @param hasEmail Has email.
     * @return Link token and ending offset, or no match.
     */
    [[nodiscard]] std::optional<std::pair<Token, std::size_t>> BareAt(
        std::size_t position,
        bool        hasEmail) const {
        if (position && !Common::IsAsciiWhitespace(source_[position - 1]) &&
            std::string_view(kBareLinkLeadingPunctuation).find(source_[position - 1]) ==
                std::string_view::npos) {
            return {};
        }
        const auto tail = source_.substr(position);
        const bool web  = tail.starts_with(kWwwPrefix);
        const bool url  = web || tail.starts_with(kHttpsPrefix) || tail.starts_with(kHttpPrefix);
        if (!url && (!hasEmail || !Common::IsAsciiAlnum(tail.substr(0, 1)))) {
            return {};
        }
        const std::size_t prefix = web ? 4 : url && tail[4] == 's' ? 8 : 7;
        if (url) {
            const auto authority = tail.substr(prefix);
            const auto host      = authority.substr(0, authority.find_first_of(kUrlAuthorityStops));
            if (host.empty() || host.find('.') == std::string_view::npos) {
                return {};
            }
        }

        /*
         * An email address is at most 254 octets. Keep unsuccessful probes bounded even when
         * the paragraph has no whitespace and contains many formatting markers.
         */
        auto        value       = url ? tail : tail.substr(0, 255);
        std::size_t parentheses = 0;
        std::size_t index       = 0;
        for (; index < value.size(); ++index) {
            const auto byte = value[index];
            if (Common::IsAsciiWhitespace(byte) || byte == '<' || byte == '>') {
                break;
            }
            if (byte == '(') {
                ++parentheses;
            } else if (byte == ')') {
                if (!parentheses) {
                    break;
                }
                --parentheses;
            } else if (
                !url && std::string_view(kBareLinkBrackets).find(byte) != std::string_view::npos) {
                break;
            }
        }
        value = value.substr(0, index);
        while (!value.empty() &&
               std::string_view(kBareLinkTrailingPunctuation).find(value.back()) !=
                   std::string_view::npos) {
            value.remove_suffix(1);
        }
        if (url) {
            if (value.size() > prefix) {
                return std::pair(
                    Token{web ? Kind::WEB : Kind::URI, value}, position + value.size());
            }
        } else if (
            value.size() <= 254 && value.find('.') != std::string_view::npos && IsEmail(value)) {
            return std::pair(Token{Kind::EMAIL, value}, position + value.size());
        }
        return {};
    }

    /**
     * @brief Determine which side of a punctuation run can serve as a style delimiter.
     * @param first Beginning of the run.
     * @param end One byte past the last marker.
     * @return Deferred delimiter token.
     */
    [[nodiscard]] Token MakeMarker(std::size_t first, std::size_t end) const noexcept {
        const auto previous            = Neighbor(source_, first, true);
        const auto next                = Neighbor(source_, end, false);
        const bool previousPunctuation = IsPunctuationScalar(previous);
        const bool nextPunctuation     = IsPunctuationScalar(next);
        const bool left =
            !IsSpace(next) && (!nextPunctuation || IsSpace(previous) || previousPunctuation);
        const bool right =
            !IsSpace(previous) && (!previousPunctuation || IsSpace(next) || nextPunctuation);
        const bool underscore = source_[first] == '_';
        return {
            .kind_         = Kind::MARK,
            .value_        = source_.substr(first, end - first),
            .marker_count_ = end - first,
            .opens_        = left && (!underscore || !right || previousPunctuation),
            .closes_       = right && (!underscore || !left || nextPunctuation)};
    }

    /**
     * @brief Emit raw chunks and higher-precedence syntax before pairing emphasis.
     * @param links True when the current content can open links.
     * @param bare True when the block contains a possible bare autolink.
     * @param email True when the block contains a possible bare email address.
     */
    void Scan(bool links, bool bare, bool email) {
        std::size_t literal = 0;
        const auto  flush   = [&](std::size_t end) {
            if (literal < end) {
                tokens_.push_back({Kind::RAW, source_.substr(literal, end - literal)});
            }
        };
        for (std::size_t index = 0; index < source_.size();) {
            const char byte = source_[index];
            if (byte == '\\' && index + 1 < source_.size() && IsPunctuation(source_[index + 1])) {
                index += 2;
                continue;
            }
            std::optional<std::pair<Token, std::size_t>> next;
            if (byte == '\n' || (byte == '\\' && source_.substr(index + 1).starts_with('\n'))) {
                auto end = index;
                while (end > literal && source_[end - 1] == ' ') {
                    --end;
                }
                flush(end);
                tokens_.push_back({byte == '\\' || index - end >= 2 ? Kind::HARD : Kind::SOFT, {}});
                index += byte == '\\' ? 2u : 1u;
                while (index < source_.size() &&
                       (source_[index] == ' ' || source_[index] == '\t')) {
                    ++index;
                }
                literal = index;
                continue;
            } else if (byte == '\x60') {
                const auto end = RunEnd(index);
                if (const auto close = CodeEnd(index, end)) {
                    next.emplace(
                        Token{Kind::CODE, source_.substr(end, *close - end)}, *close + end - index);
                } else {
                    index = end;
                    continue;
                }
            } else if (byte == '*' || byte == '_' || byte == '~') {
                const auto end = RunEnd(index);
                if (byte != '~' || end - index <= 2) {
                    next.emplace(MakeMarker(index, end), end);
                } else {
                    index = end;
                    continue;
                }
            } else if (byte == '!' && source_.substr(index + 1).starts_with('[')) {
                next = LinkAt(index + 1, true);
            } else if (links && byte == '[') {
                next = LinkAt(index, false);
            } else if (byte == '<') {
                next = AngleAt(index, links);
            } else if (bare) {
                next = BareAt(index, email);
            }
            if (next) {
                flush(index);
                tokens_.push_back(std::move(next->first));
                literal = index = next->second;
            } else {
                ++index;
            }
        }
        auto end = source_.size();
        while (end > literal && (source_[end - 1] == ' ' || source_[end - 1] == '\t')) {
            --end;
        }
        flush(end);
    }

    /**
     * @brief Match styles without reconsidering unsuccessful opener classes on every closer.
     */
    void ResolveMarks() {
        std::array<std::vector<std::size_t>, 3>   active;
        std::array<std::array<std::size_t, 6>, 3> floors{};
        for (std::size_t index = 0; index < tokens_.size(); ++index) {
            auto& closer = tokens_[index];
            if (closer.kind_ != Kind::MARK) {
                continue;
            }
            const char     marker  = closer.value_.front();
            const unsigned family  = marker == '*' ? 0 : marker == '_' ? 1 : 2;
            auto&          openers = active[family];
            const auto     key     = (closer.opens_ ? 3u : 0u) + closer.marker_count_ % 3;
            while (closer.closes_ && !closer.value_.empty()) {
                const auto match =
                    std::find_if(openers.rbegin(), openers.rend(), [&](std::size_t ordinal) {
                        if (ordinal < floors[family][key]) {
                            return true;
                        }
                        const auto& opener = tokens_[ordinal];
                        if (family == 2) {
                            return opener.value_.size() == closer.value_.size();
                        }
                        const bool multipleOfThree =
                            (opener.marker_count_ + closer.marker_count_) % 3 == 0;
                        const bool bothMultiples =
                            opener.marker_count_ % 3 == 0 && closer.marker_count_ % 3 == 0;
                        return !(closer.opens_ || opener.closes_) || !multipleOfThree ||
                               bothMultiples;
                    });
                if (match == openers.rend() || *match < floors[family][key]) {
                    floors[family][key] = index;
                    break;
                }
                const auto ordinal = *match;
                auto&      opener  = tokens_[ordinal];
                const auto length =
                    family == 2 ? closer.value_.size()
                                : std::min<std::size_t>(
                                      2, std::min(opener.value_.size(), closer.value_.size()));
                const auto style = family == 2   ? MarkdownSpanKind::STRIKE
                                   : length == 2 ? MarkdownSpanKind::STRONG
                                                 : MarkdownSpanKind::EMPHASIS;
                opener.value_.remove_suffix(length);
                closer.value_.remove_prefix(length);
                marks_.emplace_back(style, opener.openings_);
                opener.openings_ = marks_.size();
                marks_.emplace_back(style, closer.closings_);
                closer.closings_ = marks_.size();
                for (auto& stack : active) {
                    while (!stack.empty() && stack.back() > ordinal) {
                        stack.pop_back();
                    }
                }
                if (opener.value_.empty()) {
                    openers.pop_back();
                }
            }
            if (closer.opens_ && !closer.value_.empty()) {
                openers.push_back(index);
            }
        }
    }

    /**
     * @brief Deliver plain text using a borrowed slice when it needs no decoding.
     * @param value Source text outside of a code block.
     */
    void EmitText(std::string_view value) {
        if (value.empty()) {
            return;
        }
        constexpr std::string_view kSpecial{kEscapeScanCharacters, 3};
        if (value.find_first_of(kSpecial) == std::string_view::npos) {
            sink_.Text(MarkdownTextKind::TEXT, value);
        } else {
            sink_.Text(MarkdownTextKind::TEXT, DecodeMarkdownText(value));
        }
    }

    /**
     * @brief Emit paired markers and recursively resolve the visible labels of links and images.
     * @param depth Number of enclosing labels.
     * @param links True when images can have links in their alternate text.
     */
    void Emit(unsigned depth, bool links) {
        std::vector<MarkdownSpanKind> closing;
        for (const auto& token : tokens_) {
            switch (token.kind_) {
            case Kind::RAW:     EmitText(token.value_); break;
            case Kind::LITERAL: sink_.Text(MarkdownTextKind::TEXT, token.value_); break;
            case Kind::MARK:
                for (auto mark = token.closings_; mark; mark = marks_[mark - 1].second) {
                    closing.push_back(marks_[mark - 1].first);
                }
                for (auto mark = closing.rbegin(); mark != closing.rend(); ++mark) {
                    sink_.LeaveSpan(*mark);
                }
                closing.clear();
                EmitText(token.value_);
                for (auto mark = token.openings_; mark; mark = marks_[mark - 1].second) {
                    sink_.EnterSpan(marks_[mark - 1].first);
                }
                break;
            case Kind::CODE: {
                std::string text(token.value_);
                std::ranges::replace(text, '\n', ' ');
                auto value = std::string_view(text);
                if (value.starts_with(' ') && value.ends_with(' ') &&
                    value.find_first_not_of(' ') != std::string_view::npos) {
                    value = value.substr(1, value.size() - 2);
                }
                sink_.EnterSpan(MarkdownSpanKind::CODE);
                sink_.Text(MarkdownTextKind::CODE, value);
                sink_.LeaveSpan(MarkdownSpanKind::CODE);
                break;
            }
            case Kind::LINK:
            case Kind::IMAGE: {
                const auto kind =
                    token.kind_ == Kind::LINK ? MarkdownSpanKind::LINK : MarkdownSpanKind::IMAGE;
                sink_.EnterSpan(kind, DecodeMarkdownText(token.destination_));
                InlineParser(token.value_, references_, sink_)
                    .Parse(depth + 1, links && token.kind_ == Kind::IMAGE);
                sink_.LeaveSpan(kind);
                break;
            }
            case Kind::URI:
            case Kind::EMAIL:
            case Kind::WEB:   {
                std::string destination(
                    token.kind_ == Kind::EMAIL ? kMailtoPrefix
                    : token.kind_ == Kind::WEB ? kHttpPrefix
                                               : kEmptyText);
                destination.append(token.value_);
                sink_.EnterSpan(MarkdownSpanKind::LINK, destination);
                sink_.Text(MarkdownTextKind::TEXT, token.value_);
                sink_.LeaveSpan(MarkdownSpanKind::LINK);
                break;
            }
            case Kind::SOFT: sink_.Text(MarkdownTextKind::SOFT_BREAK); break;
            case Kind::HARD: sink_.Text(MarkdownTextKind::HARD_BREAK); break;
            }
        }
    }

    /**
     * @brief Borrowed UTF-8 input for the current inline block.
     */
    std::string_view source_;

    /**
     * @brief Reference definitions available in this document.
     */
    const MarkdownReferences& references_;

    /**
     * @brief Rich text receiver.
     */
    MarkdownSyntaxSink& sink_;

    /**
     * @brief Opening and matching closing bracket offsets in source order.
     */
    std::vector<std::pair<std::size_t, std::size_t>> brackets_;

    /**
     * @brief First indexed bracket not yet inspected by the forward scanner.
     */
    std::size_t next_bracket_ = 0;

    /**
     * @brief Last possible tail of an explicit link, or npos when all are unfinished.
     */
    std::size_t last_target_close_ = std::string_view::npos;

    /**
     * @brief Backtick offsets grouped by run length to avoid repeated source searches.
     */
    std::unordered_map<std::size_t, std::vector<std::size_t>> backticks_;

    /**
     * @brief Deferred visual tokens for a single inline block.
     */
    std::vector<Token> tokens_;

    /**
     * @brief Linked start and end marks, with zero terminating the list.
     */
    std::vector<std::pair<MarkdownSpanKind, std::size_t>> marks_;
};

}

/**
 * @brief Canonicalize a reference label across spaces and line endings.
 * @param value Borrowed label text.
 * @return Normalized spelling for use as a document key.
 */
std::string NormalizeMarkdownReference(std::string_view value) {
    constexpr std::pair<char32_t, std::string_view> kCaseFolds[]{
#include "markdown-case-fold.inc"
    };
    std::string label;
    bool        space = false;
    while (!value.empty()) {
        const auto scalar = Common::ConsumeUtf8(value);
        if (!scalar) {
            return {};
        }
        if (IsSpace(*scalar)) {
            space = !label.empty();
            continue;
        }
        if (space) {
            label.push_back(' ');
            space = false;
        }
        if (*scalar < 0x80) {
            label.push_back(Common::LowerAscii(static_cast<char>(*scalar)));
            continue;
        }
        const auto folded = std::ranges::lower_bound(
            kCaseFolds, *scalar, {}, [](const auto& entry) { return entry.first; });
        if (folded != std::end(kCaseFolds) && folded->first == *scalar) {
            label.append(folded->second);
        } else {
            static_cast<void>(Common::AppendUtf8(label, *scalar));
        }
    }
    return label;
}

/**
 * @brief Read an escaped Markdown destination with bounded parenthesis nesting.
 * @param value Source at the first destination byte.
 * @return Borrowed destination and consumed bytes.
 */
std::optional<std::pair<std::string_view, std::size_t>> ReadMarkdownDestination(
    std::string_view value) {
    if (value.starts_with('<')) {
        for (std::size_t index = 1; index < value.size(); ++index) {
            if (value[index] == '\n' || value[index] == '\r' || value[index] == '<') {
                break;
            }
            if (value[index] == '>') {
                return std::pair(value.substr(1, index - 1), index + 1);
            }
            if (value[index] == '\\' && index + 1 < value.size() &&
                IsPunctuation(value[index + 1])) {
                ++index;
            }
        }
        return {};
    }
    unsigned    depth = 0;
    std::size_t index = 0;
    for (; index < value.size() && !Common::IsAsciiWhitespace(value[index]); ++index) {
        const auto byte = value[index];
        if (byte == '\\' && index + 1 < value.size() && IsPunctuation(value[index + 1])) {
            ++index;
        } else if (byte == '(') {
            if (++depth > 32) {
                return {};
            }
        } else if (byte == ')') {
            if (!depth) {
                break;
            }
            --depth;
        } else if (static_cast<unsigned char>(byte) < 0x20) {
            return {};
        }
    }
    return index != 0 && depth == 0 ? std::optional(std::pair(value.substr(0, index), index))
                                    : std::nullopt;
}

/**
 * @brief Validate the delimiters on an optional link title.
 * @param value Source starting at the title.
 * @return Number of recognized bytes.
 */
std::optional<std::size_t> ReadMarkdownLinkTitle(std::string_view value) {
    if (value.empty() ||
        std::string_view(kLinkTitleOpeners).find(value.front()) == std::string_view::npos) {
        return {};
    }
    const auto delimiter = value.front() == '(' ? ')' : value.front();
    for (std::size_t index = 1; index < value.size(); ++index) {
        if (value[index] == delimiter) {
            return index + 1;
        }
        if (delimiter == ')' && value[index] == '(') {
            return {};
        }
        if (value[index] == '\\' && index + 1 < value.size() && IsPunctuation(value[index + 1])) {
            ++index;
        }
    }
    return {};
}

/**
 * @brief Resolve inline syntax inside one logical block.
 * @param source UTF-8 inline block.
 * @param references Document reference link definitions.
 * @param sink Native text receiver.
 */
void ParseMarkdownInline(
    std::string_view          source,
    const MarkdownReferences& references,
    MarkdownSyntaxSink&       sink) {
    InlineParser(source, references, sink).Parse();
}

}
