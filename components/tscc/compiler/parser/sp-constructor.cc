/**
 * @file sp-constructor.cc
 * @brief Constructor recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Constructor production.
 * @code
 * <Constructor> ::= "constructor" "(" <Parameters> ")" <FunctionBody>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::Constructor(Node* node) {
    arena_.Resolve(node, K::CONSTRUCTOR);
    ++index_;
    MemberBody(node);
    return Finish(node);
}

}
