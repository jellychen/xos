/**
 * @file sp-intersection-type.cc
 * @brief IntersectionType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the IntersectionType production.
 * @code
 * <IntersectionType> ::= <PostfixType> <IntersectionTail>
 *     | "&" <PostfixType> <IntersectionTail>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::IntersectionType() {
    if (At(K::AMPERSAND_TOKEN)) {
        auto* node = Begin(K::INTERSECTION_TYPE);
        IntersectionTail(node);
        return Finish(node);
    }

    auto* first = PostfixType();
    if (!At(K::AMPERSAND_TOKEN)) {
        return first;
    }

    auto* node = Wrap(K::INTERSECTION_TYPE, first);
    IntersectionTail(node);
    return Finish(node);
}

}
