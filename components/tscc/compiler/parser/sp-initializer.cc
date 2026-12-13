/**
 * @file sp-initializer.cc
 * @brief Initializer recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Initializer production.
 * @code
 * <Initializer> ::= <VariableDeclarationList>
 *     | <Expression>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Initializer(Node* node) {
    if (At(K::SEMICOLON_TOKEN)) {
        return;
    }

    /*
     * The first unparenthesized in belongs to the loop header.
     */
    const bool declaration =
        IsVariableStart() &&
        !(At(K::USING_KEYWORD) && Peek(1).kind_ == K::OF_KEYWORD &&
          Peek(2).kind_ != K::EQUALS_TOKEN && Peek(2).kind_ != K::COLON_TOKEN &&
          Peek(2).kind_ != K::SEMICOLON_TOKEN);
    const auto outer = flags_;
    flags_ |= Flags::kDisallowIn;
    auto* init = declaration ? VariableDeclarationList() : Expression();
    flags_     = outer;
    if (declaration) {
        init->flags_ &= ~Flags::kDisallowIn;
    }
    Add(node, init);
}

}
