/**
 * @file sp-signature.cc
 * @brief Signature recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Signature production.
 * @code
 * <Signature> ::= <TypeParameters> "(" <Parameters> ")" <Annotation>
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Signature(Node* node) {
    TypeParameters(node);
    Parameters(node);
    if ((node->kind_ == K::CALL_SIGNATURE || node->kind_ == K::CONSTRUCT_SIGNATURE) &&
        At(K::EQUALS_GREATER_THAN_TOKEN)) {
        Error(1005);
        ++index_;
        Add(node, ResultType());
    } else {
        Annotation(node);
    }
}

}
