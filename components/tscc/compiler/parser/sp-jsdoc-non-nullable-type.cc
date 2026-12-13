/**
 * @file sp-jsdoc-non-nullable-type.cc
 * @brief Exclude null from the documented type.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Exclude null from the documented type.
 * @code
 * <JSDocNonNullableType> ::= "!" <PostfixType>
 *     | <PostfixType> "!"
 * @endcode
 * @param left Completed operand, or null for a prefix marker.
 * @return Arena-owned type.
 */
Node* Parser::JSDocNonNullableType(Node* left) {
    auto* node = left ? Wrap(K::JSDOC_NON_NULLABLE_TYPE, left) : Begin(K::JSDOC_NON_NULLABLE_TYPE);
    ++index_;
    if (!left) {
        Add(node, PostfixType());
    }
    return Finish(node);
}

}
