/**
 * @file sp-index-signature.cc
 * @brief IndexSignature recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the IndexSignature production.
 * @code
 * <IndexSignature> ::= "[" <Parameters> "]" <Annotation> <MemberEnd>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::IndexSignature(Node* node) {
    arena_.Resolve(node, K::INDEX_SIGNATURE);
    ++index_;
    while (!At(K::CLOSE_BRACKET_TOKEN) && !At(K::END_OF_FILE)) {
        Add(node, Parameter());
        if (!Take(K::COMMA_TOKEN)) {
            break;
        }
    }
    Expect(K::CLOSE_BRACKET_TOKEN);
    Annotation(node);
    MemberEnd();
    return Finish(node);
}

}
