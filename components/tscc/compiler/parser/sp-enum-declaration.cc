/**
 * @file sp-enum-declaration.cc
 * @brief EnumDeclaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Modifiers are already attached. The cursor points at the declaration keyword.
 * @code
 * <EnumDeclaration> ::= <Modifiers> "enum" <Identifier> "{" <EnumMembers> "}"
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::EnumDeclaration(Node* node) {
    arena_.Resolve(node, K::ENUM_DECLARATION);
    ConsumeKeyword();
    Add(node,
        Peek().kind_ >= K::BREAK_KEYWORD && Peek().kind_ < K::IMPLEMENTS_KEYWORD ? Missing(1359)
                                                                                 : Name());
    if (!Take(K::OPEN_BRACE_TOKEN)) {
        Error(1005);
        return Finish(node);
    }
    const auto outer = flags_;
    flags_ &= ~(Flags::kYieldContext | Flags::kAwaitContext);
    EnumMembers(node);
    flags_ = outer;
    Expect(K::CLOSE_BRACE_TOKEN);
    return Finish(node);
}

}
