/**
 * @file sp-optional-mark.cc
 * @brief OptionalMark recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the OptionalMark production.
 * @code
 * <OptionalMark> ::= "?"
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::OptionalMark(Node* node) {
    if (At(K::QUESTION_TOKEN)) {
        Add(node, Leaf());
    }
}

}
