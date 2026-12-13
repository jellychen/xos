/**
 * @file sp-class-member-start.cc
 * @brief Distinguish misplaced declarations from keyword-named class members.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Allow keyword names when followed by a member suffix or an implicit semicolon.
 * @return True when the class member recognizer should run.
 */
bool Parser::ClassMemberStart() const {
    switch (Peek().kind_) {
    case K::IDENTIFIER:
    case K::PRIVATE_IDENTIFIER:
    case K::STRING_LITERAL:
    case K::NUMERIC_LITERAL:
    case K::BIG_INT_LITERAL:
    case K::AT_TOKEN:
    case K::OPEN_BRACKET_TOKEN:
    case K::ASTERISK_TOKEN:
    case K::GET_KEYWORD:
    case K::SET_KEYWORD:
    case K::PUBLIC_KEYWORD:
    case K::PRIVATE_KEYWORD:
    case K::PROTECTED_KEYWORD:
    case K::STATIC_KEYWORD:
    case K::CONST_KEYWORD:
    case K::IN_KEYWORD:
    case K::OUT_KEYWORD:        return true;
    default:                    break;
    }
    if (Peek().kind_ < K::BREAK_KEYWORD) {
        return false;
    }
    if (Modifier() || Peek(1).newline_) {
        return true;
    }
    switch (Peek(1).kind_) {
    case K::OPEN_PAREN_TOKEN:
    case K::OPEN_BRACKET_TOKEN:
    case K::LESS_THAN_TOKEN:
    case K::EXCLAMATION_TOKEN:
    case K::COLON_TOKEN:
    case K::EQUALS_TOKEN:
    case K::QUESTION_TOKEN:
    case K::SEMICOLON_TOKEN:
    case K::CLOSE_BRACE_TOKEN:
    case K::END_OF_FILE:        return true;
    default:                    return false;
    }
}

}
