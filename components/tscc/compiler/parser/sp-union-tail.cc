/**
 * @file sp-union-tail.cc
 * @brief UnionTail recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the UnionTail production.
 * @code
 * <UnionTail> ::= "|" <IntersectionType> <UnionTail>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::UnionTail(Node* node) {
    while (Take(K::BAR_TOKEN)) {
        auto* type = IntersectionType();
        Add(node, type);
        if (type->kind_ == K::FUNCTION_TYPE || type->kind_ == K::CONSTRUCTOR_TYPE) {
            const int code = type->kind_ == K::FUNCTION_TYPE ? 1385 : 1386;
            errors_.push_back({code, type->pos_, type->end_, type->first_});
            pending_error_ = true;
        }
    }
}

}
