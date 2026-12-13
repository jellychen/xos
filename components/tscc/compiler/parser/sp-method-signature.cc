/**
 * @file sp-method-signature.cc
 * @brief MethodSignature recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The name and optional marker are attached. Resume at the type parameters or opening
 * parenthesis.
 * @code
 * <MethodSignature> ::= <Name> <OptionalMark> <Signature> <MemberEnd>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::MethodSignature(Node* node) {
    arena_.Resolve(node, K::METHOD_SIGNATURE);
    Signature(node);
    MemberEnd();
    return Finish(node);
}

}
