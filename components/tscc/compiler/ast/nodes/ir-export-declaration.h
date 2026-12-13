/**
 * @file ir-export-declaration.h
 * @brief Generated ExportDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_EXPORT_DECLARATION_H
#define TSCC_AST_NODES_IR_EXPORT_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Publishes bindings from the current module or re-exports another module.
 */
class ExportDeclaration final : public SyntaxNode<Kind::EXPORT_DECLARATION> {
public:

    using SyntaxNode<Kind::EXPORT_DECLARATION>::SyntaxNode;
};

}

#endif
