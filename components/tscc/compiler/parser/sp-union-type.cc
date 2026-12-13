/**
 * @file sp-union-type.cc
 * @brief UnionType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the UnionType production.
 * @code
 * <UnionType> ::= <IntersectionType> <UnionTail>
 *     | "|" <IntersectionType> <UnionTail>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::UnionType() {
    if (At(K::BAR_TOKEN)) {
        auto* node = Begin(K::UNION_TYPE);
        UnionTail(node);
        return Finish(node);
    }

    auto* first = IntersectionType();
    if (!At(K::BAR_TOKEN)) {
        return first;
    }

    auto* node = Wrap(K::UNION_TYPE, first);
    UnionTail(node);
    return Finish(node);
}

}
