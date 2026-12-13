/**
 * @file sp-arguments.cc
 * @brief Arguments recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The callee and any explicit type arguments have already been attached.
 * @code
 * <Arguments> ::= "(" <Elements> ")"
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Arguments(Node* node) {
    Expect(K::OPEN_PAREN_TOKEN);
    const auto outer = flags_;
    flags_ &= ~(Flags::kDisallowIn | Flags::kDecoratorContext);
    Elements(node, K::CLOSE_PAREN_TOKEN);
    flags_ = outer;
    Expect(K::CLOSE_PAREN_TOKEN);
}

}
