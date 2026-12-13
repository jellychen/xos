/**
 * @file sp-call-expression.cc
 * @brief CallExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The receiver is complete. Read one suffix and propagate the optional chain flag.
 * @code
 * <CallExpression> ::= <TypeArguments> <Arguments>
 *     | "?." <TypeArguments> <Arguments>
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::CallExpression(Node* left) {
    auto*      node  = Chain(K::CALL_EXPRESSION, left);
    const auto first = index_;
    TypeArguments(node);
    if (left->kind_ == K::SUPER_KEYWORD && index_ != first) {
        const auto& open = tokens_[first];
        errors_.push_back({2754, open.start_, tokens_[index_ - 1].end_, open.byte_});
    }
    Arguments(node);
    return Finish(node);
}

}
