/**
 * @file sp-decorator.cc
 * @brief Decorator recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Decorator production.
 * @code
 * <Decorator> ::= "@" <UnaryOperand>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Decorator() {
    auto* node = Begin(K::DECORATOR);
    ++index_;
    const auto outer = flags_;
    flags_ |= Flags::kDecoratorContext;
    if (At(K::AWAIT_KEYWORD) && (flags_ & Flags::kAwaitContext)) {
        auto* missing = Missing(1109);
        ++index_;
        Add(node, ExpressionSuffix(missing));
    } else {
        Add(node, At(K::LESS_THAN_TOKEN) ? Missing(1109) : UnaryOperand());
    }
    flags_ = outer;
    return Finish(node);
}

}
