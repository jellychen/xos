/**
 * @file sp-intersection-tail.cc
 * @brief IntersectionTail recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the IntersectionTail production.
 * @code
 * <IntersectionTail> ::= "&" <PostfixType> <IntersectionTail>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::IntersectionTail(Node* node) {
    while (Take(K::AMPERSAND_TOKEN)) {
        auto* type = PostfixType();
        Add(node, type);
        if (type->kind_ == K::FUNCTION_TYPE || type->kind_ == K::CONSTRUCTOR_TYPE) {
            const int code = type->kind_ == K::FUNCTION_TYPE ? 1387 : 1388;
            errors_.push_back({code, type->pos_, type->end_, type->first_});
            pending_error_ = true;
        }
    }
}

}
