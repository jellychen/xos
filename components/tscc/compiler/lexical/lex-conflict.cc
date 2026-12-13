/**
 * @file lex-conflict.cc
 * @brief Recover the current branch of a file containing merge conflict markers.
 */

#include "lex-cursor.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Confirm the marker width and line boundary before treating punctuation as trivia.
 * @return True for a marker at the current offset.
 */
bool Cursor::ConflictStart() const noexcept {
    const auto ch = Peek();
    if ((ch != '<' && ch != '>' && ch != '|' && ch != '=') || Peek(1) != ch ||
        source_.size() - offset_ <= 7 || (ch != '=' && Peek(7) != ' ')) {
        return false;
    }
    if (offset_ && source_[offset_ - 1] != '\r' && source_[offset_ - 1] != '\n' &&
        (offset_ < 3 || !Cursor(source_.substr(offset_ - 3)).Line())) {
        return false;
    }
    for (size_t i = 2; i < 7; ++i) {
        if (Peek(i) != ch) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Keep the first branch and skip the base and incoming sections separately.
 */
void Cursor::Conflict() noexcept {
    const auto marker = Peek();
    offset_ += 7;
    if (marker == '<' || marker == '>') {
        while (!Done() && !Line()) {
            ++offset_;
        }
        return;
    }
    while (!Done()) {
        if ((Peek() == '=' || Peek() == '>') && Peek() != marker && ConflictStart()) {
            return;
        }
        ++offset_;
    }
}

}
