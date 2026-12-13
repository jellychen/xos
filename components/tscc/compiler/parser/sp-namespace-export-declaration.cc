/**
 * @file sp-namespace-export-declaration.cc
 * @brief NamespaceExportDeclaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the NamespaceExportDeclaration production.
 * @code
 * <NamespaceExportDeclaration> ::= "export" "as" "namespace" <Identifier> <Semi>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::NamespaceExportDeclaration(Node* node) {
    arena_.Resolve(node, K::NAMESPACE_EXPORT_DECLARATION);
    ++index_;
    Expect(K::AS_KEYWORD);
    Expect(K::NAMESPACE_KEYWORD);
    Add(node, Name());
    Semi();
    return Finish(node);
}

}
