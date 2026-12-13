/**
 * @file sp-jsdoc-nullable-type.cc
 * @brief Allow null in the documented type.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Allow null in the documented type.
 * @code
 * <JSDocNullableType> ::= "?" <PostfixType>
 *     | <PostfixType> "?"
 * @endcode
 * @param left Completed operand, or null for a prefix marker.
 * @return Arena-owned type.
 */
Node* Parser::JSDocNullableType(Node* left) {
    auto* node = left ? Wrap(K::JSDOC_NULLABLE_TYPE, left) : Begin(K::JSDOC_NULLABLE_TYPE);
    ++index_;
    if (!left) {
        Add(node, PostfixType());
    }
    return Finish(node);
}

}
