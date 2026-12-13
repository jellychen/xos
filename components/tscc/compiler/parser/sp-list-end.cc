/**
 * @file sp-list-end.cc
 * @brief Identify list terminators including grammar-specific recovery tokens.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Keep tokens such as a for-of delimiter available to the enclosing production.
 * @param list Context at the cursor.
 * @return Whether to finish the list before this token.
 */
bool Parser::ListEnd(List list) const {
    if (At(K::END_OF_FILE)) {
        return true;
    }
    switch (list) {
    case List::VARIABLES:
        return At(K::SEMICOLON_TOKEN) || At(K::CLOSE_BRACE_TOKEN) || Peek().newline_ ||
               At(K::IN_KEYWORD) || At(K::OF_KEYWORD) || At(K::EQUALS_GREATER_THAN_TOKEN);
    case List::ARGUMENTS:      return At(K::CLOSE_PAREN_TOKEN) || At(K::SEMICOLON_TOKEN);
    case List::PARAMETERS:     return At(K::CLOSE_PAREN_TOKEN) || At(K::CLOSE_BRACKET_TOKEN);
    case List::ARRAY:
    case List::ARRAY_BINDINGS: return At(K::CLOSE_BRACKET_TOKEN);
    default:                   return At(K::CLOSE_BRACE_TOKEN);
    }
}

}
