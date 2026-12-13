/**
 * @file sp-arrow-body.cc
 * @brief ArrowBody recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ArrowBody production.
 * @code
 * <ArrowBody> ::= <Assignment>
 *     | <Block>
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::ArrowBody(Node* node) {
    if (At(K::OPEN_BRACE_TOKEN) || At(K::VAR_KEYWORD) || At(K::RETURN_KEYWORD) ||
        At(K::CONST_KEYWORD) || At(K::IF_KEYWORD) || At(K::THROW_KEYWORD)) {
        FunctionBody(node);
    } else if (At(K::DOT_TOKEN)) {
        Add(node, Missing(1109));
    } else {
        Add(node, Assignment());
    }
}

}
