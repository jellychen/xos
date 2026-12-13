/**
 * @file sp-call-signature.cc
 * @brief CallSignature recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the CallSignature production.
 * @code
 * <CallSignature> ::= <Signature> <MemberEnd>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::CallSignature(Node* node) {
    arena_.Resolve(node, K::CALL_SIGNATURE);
    Signature(node);
    MemberEnd();
    return Finish(node);
}

}
