/**
 * @file sp-return-statement.cc
 * @brief ReturnStatement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ReturnStatement production.
 * @code
 * <ReturnStatement> ::= "return" <OptionalExpression> <Semi>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ReturnStatement() {
    auto* node = Begin(K::RETURN_STATEMENT);
    ++index_;
    if (!Peek().newline_) {
        const auto outer = flags_;
        flags_ &= ~Flags::kDisallowIn;
        OptionalExpression(node, K::SEMICOLON_TOKEN);
        flags_ = outer;
    }
    Semi();
    return Finish(node);
}

}
