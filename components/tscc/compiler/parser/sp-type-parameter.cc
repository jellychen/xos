/**
 * @file sp-type-parameter.cc
 * @brief TypeParameter recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TypeParameter production.
 * @code
 * <TypeParameter> ::= <Modifiers> <Identifier> <Constraint> <DefaultType>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::TypeParameter() {
    auto* node = Begin(K::TYPE_PARAMETER);
    Modifiers(node);
    while ((At(K::CONST_KEYWORD) || At(K::IN_KEYWORD) || At(K::OUT_KEYWORD)) &&
           Peek(1).kind_ >= K::IDENTIFIER) {
        Add(node, Leaf());
    }
    if (At(K::IN_KEYWORD)) {
        Add(node, Missing(1359));
    } else {
        Add(node, Name());
    }
    Constraint(node);
    DefaultType(node);
    return Finish(node);
}

}
