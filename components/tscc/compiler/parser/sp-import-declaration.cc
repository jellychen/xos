/**
 * @file sp-import-declaration.cc
 * @brief ImportDeclaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ImportDeclaration production.
 * @code
 * <ImportDeclaration> ::= "import" <ImportBody> <OptionalAttributes> <Semi>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::ImportDeclaration(Node* node) {
    arena_.Resolve(node, K::IMPORT_DECLARATION);
    ++index_;
    ImportBody(node);
    OptionalAttributes(node);
    Semi();
    return Finish(node);
}

}
