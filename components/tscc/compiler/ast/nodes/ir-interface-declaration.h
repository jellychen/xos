/**
 * @file ir-interface-declaration.h
 * @brief Generated InterfaceDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_INTERFACE_DECLARATION_H
#define TSCC_AST_NODES_IR_INTERFACE_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Describes a mergeable structural contract without a runtime constructor.
 */
class InterfaceDeclaration final : public SyntaxNode<Kind::INTERFACE_DECLARATION> {
public:

    using SyntaxNode<Kind::INTERFACE_DECLARATION>::SyntaxNode;
};

}

#endif
