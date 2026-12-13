/**
 * @file sp-member-path-tail.cc
 * @brief Member path suffixes.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Accumulate property and element accesses before an argument list.
 * @code
 * <MemberPathTail> ::= <PropertyAccessExpression> <MemberPathTail>
 *     | <ElementAccessExpression> <MemberPathTail>
 *     | ε
 * @endcode
 * @param left Initial constructor or heritage operand.
 * @return Arena-owned member chain.
 */
Node* Parser::MemberPathTail(Node* left) {
    while (At(K::LESS_THAN_TOKEN) || At(K::DOT_TOKEN) || At(K::OPEN_BRACKET_TOKEN) ||
           At(K::TEMPLATE_HEAD) || At(K::NO_SUBSTITUTION_TEMPLATE_LITERAL)) {
        if (At(K::LESS_THAN_TOKEN)) {
            const auto next = InstantiationStart();
            if (next != K::TEMPLATE_HEAD && next != K::NO_SUBSTITUTION_TEMPLATE_LITERAL) {
                break;
            }
            left = TaggedTemplateExpression(left);
            continue;
        }
        if (At(K::TEMPLATE_HEAD) || At(K::NO_SUBSTITUTION_TEMPLATE_LITERAL)) {
            left = TaggedTemplateExpression(left);
            continue;
        }
        left = At(K::DOT_TOKEN) ? PropertyAccessExpression(left) : ElementAccessExpression(left);
    }
    return left;
}

}
