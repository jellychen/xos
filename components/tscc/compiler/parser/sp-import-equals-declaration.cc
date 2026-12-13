/**
 * @file sp-import-equals-declaration.cc
 * @brief ImportEqualsDeclaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ImportEqualsDeclaration production.
 * @code
 * <ImportEqualsDeclaration> ::= <Modifiers> "import" <Identifier> "=" <ExternalModuleReference>
 *       <Semi>
 *     | <Modifiers> "import" <Identifier> "=" <Entity> <Semi>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::ImportEqualsDeclaration(Node* node) {
    arena_.Resolve(node, K::IMPORT_EQUALS_DECLARATION);
    ++index_;
    if (At(K::TYPE_KEYWORD) && Peek(1).kind_ != K::EQUALS_TOKEN) {
        ++index_;
    }
    Add(node, Name());
    Expect(K::EQUALS_TOKEN);
    Add(node,
        (Peek().kind_ != K::IDENTIFIER && Peek().kind_ < K::IMPLEMENTS_KEYWORD)
            ? Missing(Peek().kind_ >= K::BREAK_KEYWORD ? 1359 : 1003)
        : At(K::REQUIRE_KEYWORD) && Peek(1).kind_ == K::OPEN_PAREN_TOKEN ? ExternalModuleReference()
                                                                         : Entity());
    Semi();
    return Finish(node);
}

}
