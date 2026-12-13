/**
 * @file sp-variables.cc
 * @brief Variables recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Variables production.
 * @code
 * <Variables> ::= <VariableDeclaration>
 *     | <VariableDeclaration> "," <Variables>
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Variables(Node* node) {
    if (At(K::END_OF_FILE) || At(K::SEMICOLON_TOKEN)) {
        return;
    }
    if ((flags_ & Flags::kDisallowIn) &&
        (At(K::IN_KEYWORD) || (At(K::OF_KEYWORD) && Peek(1).kind_ >= K::IDENTIFIER &&
                               Peek(2).kind_ == K::CLOSE_PAREN_TOKEN))) {
        return;
    }
    DelimitedList(node, List::VARIABLES);
}

}
