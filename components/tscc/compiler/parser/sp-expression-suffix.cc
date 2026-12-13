/**
 * @file sp-expression-suffix.cc
 * @brief ExpressionSuffix recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Apply each suffix to the result of its predecessor without recursive left descent.
 * @code
 * <ExpressionSuffix> ::= <PropertyAccessExpression> <ExpressionSuffix>
 *     | <ElementAccessExpression> <ExpressionSuffix>
 *     | <CallExpression> <ExpressionSuffix>
 *     | <TaggedTemplateExpression> <ExpressionSuffix>
 *     | <NonNullExpression> <ExpressionSuffix>
 *     | <PostfixUnaryExpression>
 *     | ε
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @param update Permit a postfix update operator on this operand.
 * @return Arena-owned subtree.
 */
Node* Parser::ExpressionSuffix(Node* left, bool update) {
    if (left->kind_ == K::ARROW_FUNCTION || left->kind_ == K::JSX_ELEMENT ||
        left->kind_ == K::JSX_SELF_CLOSING_ELEMENT || left->kind_ == K::JSX_FRAGMENT) {
        return left;
    }
    while (!At(K::END_OF_FILE)) {
        const bool optional = At(K::QUESTION_DOT_TOKEN);
        const auto next     = Peek(optional ? 1 : 0).kind_;
        if (!optional && next == K::OPEN_BRACKET_TOKEN && (flags_ & Flags::kDecoratorContext)) {
            break;
        }
        if (next == K::OPEN_BRACKET_TOKEN) {
            left = ElementAccessExpression(left);
        } else if (next == K::OPEN_PAREN_TOKEN || (optional && next == K::LESS_THAN_TOKEN)) {
            left = CallExpression(left);
        } else if (At(K::LESS_THAN_TOKEN)) {
            const auto following = InstantiationStart();
            if (following == K::UNKNOWN ||
                (following == K::CLASS_KEYWORD && (flags_ & Flags::kDecoratorContext))) {
                break;
            }
            if (following == K::TEMPLATE_HEAD || following == K::NO_SUBSTITUTION_TEMPLATE_LITERAL) {
                left = TaggedTemplateExpression(left);
                continue;
            }
            if (following == K::OPEN_PAREN_TOKEN) {
                left = CallExpression(left);
                continue;
            }
            const auto& open     = Peek();
            auto*       instance = Wrap(K::EXPRESSION_WITH_TYPE_ARGUMENTS, left);
            TypeArguments(instance);
            left = Finish(instance);
            if (At(K::DOT_TOKEN)) {
                left = PropertyAccessExpression(left);
                errors_.push_back({1477, open.start_, instance->end_, open.byte_});
                left->flags_ |= Flags::kNodeError;
            }
        } else if (next == K::TEMPLATE_HEAD || next == K::NO_SUBSTITUTION_TEMPLATE_LITERAL) {
            left = TaggedTemplateExpression(left);
        } else if (optional || At(K::DOT_TOKEN)) {
            left = PropertyAccessExpression(left);
        } else if (!Peek().newline_ && At(K::EXCLAMATION_TOKEN)) {
            left = NonNullExpression(left);
        } else if (!Peek().newline_ && (At(K::PLUS_PLUS_TOKEN) || At(K::MINUS_MINUS_TOKEN))) {
            if (!update || left->kind_ == K::PREFIX_UNARY_EXPRESSION) {
                break;
            }
            return PostfixUnaryExpression(left);
        } else {
            break;
        }
    }
    return left;
}

}
