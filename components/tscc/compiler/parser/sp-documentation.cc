/**
 * @file sp-documentation.cc
 * @brief Documentation ranges and tag scanning for JavaScript source files.
 */

#include "sp-documentation.h"
#include "../compiler-strings.h"

namespace XOS::TSCC {

/**
 * @brief Locate documentation between consecutive significant tokens.
 * @param parser Current parser.
 * @param index Token following the trivia.
 * @param leadingOnly Ignore same-line comments after a previous token.
 */
Documentation::Documentation(Parser& parser, size_t index, bool leadingOnly)
    : parser_(parser),
      source_(parser.source_),
      first_(index ? parser.tokens_[index - 1].byte_ + parser.tokens_[index - 1].text_.size() : 0),
      limit_(parser.tokens_[index].byte_),
      position_(parser.tokens_[index].pos_) {
    if (source_.empty()) {
        return;
    }
    const auto prefix = source_.substr(0, limit_);

    /*
     * Parenthesized expressions collect trailing and leading documentation.
     * At the beginning of a file the two ranges overlap on the first line.
     * Each range introduces its own declarations in traversal order.
     */
    if (leadingOnly && !index && parser.tokens_[index].kind_ == Kind::OPEN_PAREN_TOKEN) {
        const auto lineEnd = prefix.find_first_of(Strings::kRefLines);
        for (auto at = prefix.find(Strings::kDocStart); at != prefix.npos && at < lineEnd;) {
            const auto end = prefix.find(Strings::kDocEnd, at + 2);
            if (end == prefix.npos) {
                break;
            }
            if (end > at + 2) {
                Tags(at + 3, end);
            }
            at = prefix.find(Strings::kDocStart, end + 2);
        }
    }
    for (auto at = prefix.find(Strings::kDocStart, first_); at != std::string_view::npos;) {
        const auto end = prefix.find(Strings::kDocEnd, at + 2);
        if (end == std::string_view::npos) {
            break;
        }
        if (end == at + 2) {
            at = prefix.find(Strings::kDocStart, end + 2);
            continue;
        }
        const auto preceding = prefix.substr(first_, at - first_);
        if (!leadingOnly || !index || preceding.find('\n') != preceding.npos ||
            preceding.find('\r') != preceding.npos) {
            has_comment_ = true;
            Tags(at + 3, end);
        }
        at = prefix.find(Strings::kDocStart, end + 2);
    }
}

/**
 * @brief Compute the UTF-16 width from the preceding significant token.
 * @param byte Byte boundary within the trivia.
 * @return Absolute UTF-16 position.
 */
size_t Documentation::Position(size_t byte) const {
    auto result = position_;
    for (auto i = first_; i < byte; ++i) {
        const auto ch = static_cast<unsigned char>(source_[i]);
        if ((ch & 0xc0) != 0x80) {
            result += ch >= 0xf0 ? 2 : 1;
        }
    }
    return result;
}

/**
 * @brief Create a node preserving both expanded coordinates and UTF-16 positions.
 * @param kind Syntax category.
 * @param begin Start byte.
 * @param end End byte.
 * @return Detached node in the parser arena.
 */
Node* Documentation::Make(Kind kind, size_t begin, size_t end) {
    auto* node = parser_.arena_.Make(kind);
    node->flags_ =
        Flags::kJavaScriptFile | Flags::kReparsed | (parser_.flags_ & Flags::kAwaitContext);
    node->pos_ = node->start_ = Position(begin);
    node->end_                = Position(end);
    node->first_              = begin;
    node->last_               = end;
    return node;
}

/**
 * @brief Read names, optional brackets and balanced type annotations from one comment.
 * @param begin Start of comment content.
 * @param end End of comment content.
 */
void Documentation::Tags(size_t begin, size_t end) {
    using View      = std::string_view;
    const auto text = source_.substr(0, end);
    auto       at   = text.find('@', begin);
    while (at != View::npos) {
        auto next = text.find('@', at + 1);
        while (next != View::npos && next &&
               Strings::kDocWhitespace.find(text[next - 1]) == View::npos) {
            next = text.find('@', next + 1);
        }
        const auto limit  = next == View::npos ? end : next;
        auto       cursor = at + 1;
        while (cursor < limit && text[cursor] >= 'a' && text[cursor] <= 'z') {
            ++cursor;
        }
        DocTag tag;
        tag.kind_    = text.substr(at + 1, cursor - at - 1);
        tag.first_   = at;
        tag.comment_ = begin;
        tag.last_    = limit;
        auto skip    = [&]() {
            while (cursor < limit && Strings::kDocWhitespace.find(text[cursor]) != View::npos) {
                ++cursor;
            }
        };
        const auto afterTag = cursor;
        skip();
        /*
         * A same-line star names the parameter. A continuation star only
         * separates the comment margin from the type on the next line.
         */
        const auto trivia = text.substr(afterTag, cursor - afterTag);
        if ((tag.kind_ == Strings::kDocParam || tag.kind_ == Strings::kDocArg) &&
            trivia.find('*') < trivia.find_first_of(Strings::kRefLines)) {
            at = next;
            continue;
        }
        if (cursor < limit && text[cursor] == '{') {
            const auto start = ++cursor;
            size_t     depth = 1;
            while (cursor < limit && depth) {
                if (text[cursor] == '{') {
                    ++depth;
                }
                if (text[cursor] == '}') {
                    --depth;
                }
                ++cursor;
            }
            if (!depth) {
                tag.type_ = text.substr(start, cursor - start - 1);
            }
            skip();
        }
        if (tag.kind_ == Strings::kDocTemplate) {
            tag.parameters_ = text.substr(cursor, limit - cursor);
        }
        const bool bracketed = cursor < limit && text[cursor] == '[';
        if (bracketed) {
            tag.optional_ = true;
            ++cursor;
        }
        const bool quoted = cursor < limit && text[cursor] == '`';
        if (quoted) {
            ++cursor;
        }
        if (tag.kind_ == Strings::kDocType && cursor > afterTag && text[cursor - 1] == '*' &&
            cursor < limit && text[cursor] == '=') {
            --cursor;
        }
        const auto name = cursor;
        while (cursor < limit) {
            const auto ch = text[cursor];
            if (ch == '\\' && cursor + 1 < limit && text[cursor + 1] == 'u') {
                cursor += 2;
                if (cursor < limit && text[cursor] == '{') {
                    const auto close = text.find('}', cursor);
                    if (close < limit) {
                        cursor = close + 1;
                    }
                }
                continue;
            }
            if (ch == '[' && cursor + 1 < limit && text[cursor + 1] == ']') {
                cursor += 2;
                continue;
            }
            if (ch == '-' && cursor > name && cursor + 1 < limit &&
                Strings::kDocWhitespace.find(text[cursor + 1]) == View::npos) {
                ++cursor;
                continue;
            }
            if (!(ch == '.' || ch == '_' || ch == '$' || (ch >= 'A' && ch <= 'Z') ||
                  (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'))) {
                break;
            }
            ++cursor;
        }
        tag.name_ = text.substr(name, cursor - name);
        if (quoted && cursor < limit && text[cursor] == '`') {
            ++cursor;
        }
        if (tag.type_.empty() &&
            (tag.kind_ == Strings::kDocExtends || tag.kind_ == Strings::kDocAugments ||
             tag.kind_ == Strings::kDocImplements)) {
            auto last = cursor;
            if (cursor < limit && text[cursor] == '<') {
                const auto close = text.substr(0, limit).rfind('>');
                if (close != View::npos && close > cursor) {
                    last = close + 1;
                }
            }
            tag.type_ = text.substr(name, last - name);
        }
        if (tag.type_.empty() &&
            (tag.kind_ == Strings::kDocParam || tag.kind_ == Strings::kDocArg ||
             tag.kind_ == Strings::kDocProperty || tag.kind_ == Strings::kDocProp)) {
            skip();
            if (cursor < limit && text[cursor] == '{') {
                const auto close = text.substr(0, limit).rfind('}');
                if (close != View::npos && close > cursor) {
                    tag.type_ = text.substr(cursor + 1, close - cursor - 1);
                    cursor    = close + 1;
                }
            }
        }
        if ((tag.kind_ == Strings::kDocType || tag.kind_ == Strings::kDocSatisfies ||
             tag.kind_ == Strings::kDocThis) &&
            tag.type_.empty()) {
            auto last = limit;
            while (last > name && Strings::kDocWhitespace.find(text[last - 1]) != View::npos) {
                --last;
            }
            tag.type_ = text.substr(name, last - name);
        }
        tag.optional_ |= tag.type_.ends_with('=');
        if (bracketed) {
            const auto close = text.substr(0, limit).find(']', cursor);
            if (close != View::npos) {
                cursor = close + 1;
            }
        }
        tag.described_ =
            text.substr(cursor, limit - cursor).find_first_not_of(Strings::kDocWhitespace) !=
            View::npos;
        if (!tag.described_ &&
            ((bracketed && next == View::npos) || tag.kind_ == Strings::kDocTypedef)) {
            tag.last_ = cursor;
        } else if (
            next == View::npos &&
            (tag.kind_ == Strings::kDocTemplate || tag.kind_ == Strings::kDocImport ||
             tag.kind_ == Strings::kDocType)) {
            while (tag.last_ > at &&
                   Strings::kDocWhitespace.find(text[tag.last_ - 1]) != View::npos) {
                --tag.last_;
            }
        }
        tags_.push_back(tag);
        at = next;
    }
}

}
