/**
 * @file sp-property-access-expression.cc
 * @brief PropertyAccessExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The receiver is complete. Read one suffix and propagate the optional chain flag.
 * @code
 * <PropertyAccessExpression> ::= "." <Name>
 *     | "?." <Name>
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::PropertyAccessExpression(Node* left) {
    const bool optional = At(K::QUESTION_DOT_TOKEN);
    auto*      node     = Chain(K::PROPERTY_ACCESS_EXPRESSION, left);
    if (!optional) {
        Expect(K::DOT_TOKEN);
    }
    if (At(K::AWAIT_KEYWORD) && !(flags_ & Flags::kAwaitContext)) {
        possible_await_ = true;
    }
    if (Peek().newline_ && Peek().kind_ >= K::IDENTIFIER && !Peek(1).newline_ &&
        Peek(1).kind_ >= K::IDENTIFIER) {
        Add(node, Missing(1003));
    } else {
        const auto& name = Peek();
        Add(node, Name());
        if ((node->flags_ & Flags::kOptionalChain) && name.kind_ == K::PRIVATE_IDENTIFIER) {
            errors_.push_back({18030, name.start_, name.end_, name.byte_});
            pending_error_ = true;
        }
    }
    return Finish(node);
}

}
