/**
 * @file sp-omitted-expression.cc
 * @brief OmittedExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the OmittedExpression production.
 * @code
 * <OmittedExpression> ::= ε
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::OmittedExpression() {
    auto* node   = Begin(K::OMITTED_EXPRESSION);
    node->start_ = node->end_ = node->pos_;
    node->last_ = node->limit_ = node->first_;
    return node;
}

}
