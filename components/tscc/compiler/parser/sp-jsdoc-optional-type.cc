/**
 * @file sp-jsdoc-optional-type.cc
 * @brief Allow an omitted argument.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Allow an omitted argument.
 * @code
 * <JSDocOptionalType> ::= <Type> "="
 * @endcode
 * @param left Completed operand, or null for a prefix marker.
 * @return Arena-owned type.
 */
Node* Parser::JSDocOptionalType(Node* left) {
    auto* node = Wrap(K::JSDOC_OPTIONAL_TYPE, left);
    ++index_;
    return Finish(node);
}

}
