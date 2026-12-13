/**
 * @file ir-import-declaration.h
 * @brief Generated ImportDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_IMPORT_DECLARATION_H
#define TSCC_AST_NODES_IR_IMPORT_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Loads a module and optionally binds its exported names.
 */
class ImportDeclaration final : public SyntaxNode<Kind::IMPORT_DECLARATION> {
public:

    using SyntaxNode<Kind::IMPORT_DECLARATION>::SyntaxNode;
};

}

#endif
