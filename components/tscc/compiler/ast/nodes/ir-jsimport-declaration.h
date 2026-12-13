/**
 * @file ir-jsimport-declaration.h
 * @brief Generated JSImportDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSIMPORT_DECLARATION_H
#define TSCC_AST_NODES_IR_JSIMPORT_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Represents an import introduced by JavaScript documentation.
 */
class JSImportDeclaration final : public SyntaxNode<Kind::JSIMPORT_DECLARATION> {
public:

    using SyntaxNode<Kind::JSIMPORT_DECLARATION>::SyntaxNode;
};

}

#endif
