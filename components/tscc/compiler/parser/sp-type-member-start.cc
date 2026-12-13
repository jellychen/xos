/**
 * @file sp-type-member-start.cc
 * @brief Lookahead for interface and type literal members.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Distinguish a property name from a statement following a missing closing brace.
 * @return True for a signature, computed name or property followed by member punctuation.
 */
bool Parser::TypeMemberStart() const {
    if (At(K::OPEN_PAREN_TOKEN) || At(K::LESS_THAN_TOKEN) || At(K::GET_KEYWORD) ||
        At(K::SET_KEYWORD) || At(K::OPEN_BRACKET_TOKEN) || Modifier()) {
        return true;
    }
    if (Peek().kind_ < K::IDENTIFIER && !At(K::STRING_LITERAL) && !At(K::NUMERIC_LITERAL) &&
        !At(K::BIG_INT_LITERAL)) {
        return false;
    }
    switch (Peek(1).kind_) {
    case K::OPEN_PAREN_TOKEN:
    case K::LESS_THAN_TOKEN:
    case K::QUESTION_TOKEN:
    case K::COLON_TOKEN:
    case K::COMMA_TOKEN:
    case K::SEMICOLON_TOKEN:
    case K::CLOSE_BRACE_TOKEN:
    case K::END_OF_FILE:       return true;
    default:                   return Peek(1).newline_;
    }
}

}
