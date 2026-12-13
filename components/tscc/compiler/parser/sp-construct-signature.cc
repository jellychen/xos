/**
 * @file sp-construct-signature.cc
 * @brief ConstructSignature recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ConstructSignature production.
 * @code
 * <ConstructSignature> ::= "new" <Signature> <MemberEnd>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::ConstructSignature(Node* node) {
    arena_.Resolve(node, K::CONSTRUCT_SIGNATURE);
    ++index_;
    Signature(node);
    MemberEnd();
    return Finish(node);
}

}
