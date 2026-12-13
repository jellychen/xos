/**
 * @file sp-variable-keyword.cc
 * @brief VariableKeyword recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the VariableKeyword production.
 * @code
 * <VariableKeyword> ::= "let"
 *     | "const"
 *     | "var"
 *     | "using"
 *     | "await" "using"
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::VariableKeyword(Node* node) {
    if (At(K::CONST_KEYWORD)) {
        node->flags_ |= Flags::kConst;
    } else if (At(K::LET_KEYWORD)) {
        node->flags_ |= Flags::kLet;
    } else if (At(K::USING_KEYWORD)) {
        node->flags_ |= Flags::kUsing;
    } else if (Take(K::AWAIT_KEYWORD)) {
        node->flags_ |= Flags::kAwaitUsing;
    }
    ConsumeKeyword();
}

}
