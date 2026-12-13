/**
 * @file sp-element-access-expression.cc
 * @brief ElementAccessExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The receiver is complete. Read one suffix and propagate the optional chain flag.
 * @code
 * <ElementAccessExpression> ::= "[" <Expression> "]"
 *     | "?." "[" <Expression> "]"
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::ElementAccessExpression(Node* left) {
    auto* node = Chain(K::ELEMENT_ACCESS_EXPRESSION, left);
    Expect(K::OPEN_BRACKET_TOKEN);
    const auto outer = flags_;
    flags_ &= ~(Flags::kDisallowIn | Flags::kDecoratorContext);
    Add(node, At(K::CLOSE_BRACKET_TOKEN) ? Missing(1011) : Expression());
    flags_ = outer;
    Expect(K::CLOSE_BRACKET_TOKEN);
    return Finish(node);
}

}
