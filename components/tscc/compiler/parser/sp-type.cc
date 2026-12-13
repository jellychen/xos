/**
 * @file sp-type.cc
 * @brief Type recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Type production.
 * @code
 * <Type> ::= <UnionType> <ConditionalType>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Type() {
    /*
     * Type syntax never inherits the enclosing async function's await context.
     */
    const auto outer = flags_;
    flags_ &= ~(Flags::kAwaitContext | Flags::kYieldContext);
    auto* result = ConditionalType(UnionType());
    flags_       = outer;
    return result;
}

}
