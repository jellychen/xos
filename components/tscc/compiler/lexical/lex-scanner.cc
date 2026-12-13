/**
 * @file lex-scanner.cc
 * @brief Scan literals, identifiers, comments and longest-match punctuation.
 */

#include "lex-scanner.h"
#include "../compiler-strings.h"
#include "lex-cursor.h"
#include "lex-spelling.h"

#include <memory>

namespace XOS::TSCC {

namespace {
using K    = Kind;
using View = std::string_view;

/**
 * @brief Count UTF-16 units in a UTF-8 slice.
 * @param text Complete byte sequence.
 * @return Length in compiler coordinates.
 */
size_t Width(View text) {
    size_t         width = 0;
    Detail::Cursor cursor(text);
    while (!cursor.Done()) {
        if (cursor.Peek() < 0x80) {
            ++cursor.offset_;
            ++width;
        } else {
            size_t bytes = 0;
            width += cursor.Scalar(bytes) > 0xffff ? 2 : 1;
            cursor.offset_ += bytes;
        }
    }
    return width;
}

/**
 * @brief Recognize an operand boundary for slash rescanning.
 * @param kind Previous significant token.
 * @return Whether the token can end an operand.
 */
bool Operand(K kind) {
    return kind == K::IDENTIFIER || kind == K::PRIVATE_IDENTIFIER ||
           (kind >= K::NUMERIC_LITERAL && kind <= K::NO_SUBSTITUTION_TEMPLATE_LITERAL) ||
           kind == K::TEMPLATE_TAIL || kind == K::CLOSE_PAREN_TOKEN ||
           kind == K::CLOSE_BRACKET_TOKEN || kind == K::TRUE_KEYWORD || kind == K::FALSE_KEYWORD ||
           kind == K::NULL_KEYWORD || kind == K::THIS_KEYWORD || kind == K::PLUS_PLUS_TOKEN ||
           kind == K::MINUS_MINUS_TOKEN || kind == K::UNDEFINED_KEYWORD ||
           kind == K::CLOSE_BRACE_TOKEN;
}
}

/**
 * @brief Read one complete file, tracking template nesting and automatic semicolon boundaries.
 * @param source UTF-8 buffer borrowed by the resulting stream.
 * @param tokens Reusable storage for the current translation unit.
 * @param contextual Enable contextual token combination.
 * @param trivia Preserve whitespace and comments.
 * @param jsx Enable JSX closing tags in the scanner.
 */
template <class Allocator>
void ScanTokens(
    View                           source,
    std::vector<Token, Allocator>& tokens,
    bool                           contextual,
    bool                           trivia,
    bool                           jsx) {
    tokens.clear();

    /*
     * Only interpolated templates need stack storage. Track nested object braces
     * separately for every open substitution.
     */
    using DepthAllocator = typename std::allocator_traits<Allocator>::template rebind_alloc<size_t>;
    std::vector<size_t, DepthAllocator> templates(tokens.get_allocator());
    Detail::Cursor                      cursor(source);

    /*
     * Position includes trivia, fullStart points just past the previous significant token.
     * A newline in a block comment also affects automatic semicolon insertion.
     */
    size_t position     = 0;
    size_t fullStart    = 0;
    bool   openingTag   = false;
    size_t controlDepth = 0;
    bool   controlBody  = false;
    K      previous     = K::UNKNOWN;
    bool   newline      = false;
    bool   jsDoc        = false;
    bool   deprecated   = false;
    bool   conflict     = false;

    while (!cursor.Done()) {
        /*
         * All recognizers commit a nonempty range. Unknown input consumes one scalar.
         */
        const auto begin = cursor.offset_;
        const auto byte  = cursor.Peek();
        K          kind  = K::UNKNOWN;
        bool       skip  = false;

        cursor.unterminated_ = false;
        if (cursor.ConflictStart()) {
            cursor.Conflict();
            conflict = true;
            kind     = K::CONFLICT_MARKER_TRIVIA;
            skip     = true;
        } else if (cursor.Line()) {
            newline = skip = true;
            kind           = K::NEW_LINE_TRIVIA;
            if (cursor.Take('\r')) {
                cursor.Take('\n');
            } else if (!cursor.Take('\n')) {
                /*
                 * The raw tsc scanner skips Unicode line separators even in trivia mode.
                 */
                cursor.offset_ += 3;
                ++position;
                continue;
            }
        } else if (cursor.Space()) {
            while (cursor.Space()) {
            }
            kind = K::WHITESPACE_TRIVIA;
            skip = true;
        } else if (
            (byte == '/' && cursor.Peek(1) == '/') ||
            (begin == 0 && byte == '#' && cursor.Peek(1) == '!')) {
            while (!cursor.Done() && !cursor.Line()) {
                ++cursor.offset_;
            }
            kind = byte == '#' ? K::UNKNOWN : K::SINGLE_LINE_COMMENT_TRIVIA;
            skip = true;
        } else if (byte == '/' && cursor.Peek(1) == '*') {
            jsDoc |= cursor.Peek(2) == '*' && cursor.Peek(3) != '/';
            cursor.offset_ += 2;
            cursor.unterminated_ = true;
            while (!cursor.Done()) {
                if (cursor.Peek() == '*' && cursor.Peek(1) == '/') {
                    cursor.offset_ += 2;
                    cursor.unterminated_ = false;
                    break;
                }
                newline |= cursor.Line();
                ++cursor.offset_;
            }
            if (jsDoc) {
                const auto comment = source.substr(begin, cursor.offset_ - begin);
                auto       pos     = comment.find(Strings::kDeprecatedTag);
                while (pos != View::npos) {
                    pos += Strings::kDeprecatedTag.size();
                    if (pos < comment.size() &&
                        Strings::kTagTerminators.find(comment[pos]) != View::npos) {
                        deprecated = true;
                        break;
                    }
                    pos = comment.find(Strings::kDeprecatedTag, pos);
                }
            }
            kind = K::MULTI_LINE_COMMENT_TRIVIA;
            skip = true;
        } else if (byte == '\'' || byte == '"') {
            kind = cursor.String(contextual && openingTag && previous == K::EQUALS_TOKEN);
        } else if (byte == '`' || (byte == '}' && !templates.empty() && templates.back() == 0)) {
            if (byte == '}') {
                templates.pop_back();
            }
            kind = cursor.Template();
            if (contextual && (kind == K::TEMPLATE_HEAD || kind == K::TEMPLATE_MIDDLE)) {
                templates.push_back(0);
            }
        } else if (
            (byte >= '0' && byte <= '9') ||
            (byte == '.' && cursor.Peek(1) >= '0' && cursor.Peek(1) <= '9')) {
            kind = cursor.Number();
        } else if (
            contextual && byte == '/' && !(jsx && cursor.Peek(1) == '>') &&
            (controlBody || !Operand(previous) || (previous == K::CLOSE_BRACE_TOKEN && newline))) {
            kind = cursor.RegExp();
        } else {
            if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || byte >= 128 ||
                byte == '_' || byte == '$' || byte == '#' || byte == '\\') {
                kind = cursor.Word();
                if (byte == '#' && kind == K::UNKNOWN && cursor.Peek(1) != '!') {
                    ++cursor.offset_;
                    kind = K::PRIVATE_IDENTIFIER;
                }
            }

            if (kind == K::UNKNOWN) {
                kind = Detail::Punctuation(source.substr(begin), jsx);
                if (contextual && kind == K::LESS_THAN_LESS_THAN_TOKEN && Operand(previous) &&
                    cursor.Peek(2) != '=') {
                    kind = K::LESS_THAN_TOKEN;
                }
                if (kind == K::UNKNOWN) {
                    /*
                     * Malformed input must not stall the scanner.
                     */
                    size_t width = 0;
                    static_cast<void>(cursor.Scalar(width));
                    cursor.offset_ += width;
                } else {
                    cursor.offset_ += Detail::kSpellings[static_cast<size_t>(kind)].size();
                }
            }

            if (!templates.empty()) {
                if (kind == K::OPEN_BRACE_TOKEN) {
                    ++templates.back();
                } else if (kind == K::CLOSE_BRACE_TOKEN) {
                    --templates.back();
                }
            }
        }

        /*
         * Token spellings borrow the source. No strings are copied while scanning.
         */
        const auto text = source.substr(begin, cursor.offset_ - begin);
        const auto end  = position + Width(text);
        if (!skip || trivia) {
            tokens.push_back(
                {kind,
                 trivia ? position : fullStart,
                 position,
                 end,
                 begin,
                 text,
                 newline,
                 jsDoc,
                 deprecated,
                 cursor.unterminated_,
                 conflict});
        }

        if (!skip) {
            if (jsx && (kind == K::LESS_THAN_TOKEN || kind == K::GREATER_THAN_TOKEN ||
                        kind == K::SEMICOLON_TOKEN)) {
                openingTag = kind == K::LESS_THAN_TOKEN;
            }
            /*
             * A slash after a completed control header starts a statement.
             * Nested condition parentheses still end ordinary operands.
             */
            controlBody = false;
            if (kind == K::OPEN_PAREN_TOKEN &&
                (controlDepth || previous == K::IF_KEYWORD || previous == K::WHILE_KEYWORD ||
                 previous == K::FOR_KEYWORD || previous == K::WITH_KEYWORD)) {
                ++controlDepth;
            } else if (kind == K::CLOSE_PAREN_TOKEN && controlDepth) {
                controlBody = --controlDepth == 0;
            }
            cursor.unterminated_ = false;
            conflict             = false;
            previous             = kind;
            newline              = false;
            jsDoc                = false;
            deprecated           = false;
            fullStart            = end;
        }
        position = end;
    }

    tokens.push_back(
        {K::END_OF_FILE,
         trivia ? position : fullStart,
         position,
         position,
         source.size(),
         {},
         newline,
         jsDoc,
         deprecated,
         cursor.unterminated_,
         conflict});
}

/**
 * @brief Scan a complete file into caller-owned token storage.
 * @param source Borrowed UTF-8 source.
 * @param tokens Destination preserving its original allocator.
 * @param contextual Enable regular expression and template rescans.
 * @param trivia Emit whitespace and comments separately.
 * @param jsx Enable JSX closing tags in the scanner.
 */
void Scan(View source, std::vector<Token>& tokens, bool contextual, bool trivia, bool jsx) {
    ScanTokens(source, tokens, contextual, trivia, jsx);
}

/**
 * @brief Scan a complete file into caller-owned token storage.
 * @param source Borrowed UTF-8 source.
 * @param tokens Destination preserving its original allocator.
 * @param contextual Enable regular expression and template rescans.
 * @param trivia Emit whitespace and comments separately.
 * @param jsx Enable JSX closing tags in the scanner.
 */
void Scan(View source, std::pmr::vector<Token>& tokens, bool contextual, bool trivia, bool jsx) {
    ScanTokens(source, tokens, contextual, trivia, jsx);
}
}
