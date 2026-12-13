/**
 * @file ir-type-alias-declaration.h
 * @brief Generated TypeAliasDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TYPE_ALIAS_DECLARATION_H
#define TSCC_AST_NODES_IR_TYPE_ALIAS_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Gives a type expression a reusable name with optional type parameters.
 */
class TypeAliasDeclaration final : public SyntaxNode<Kind::TYPE_ALIAS_DECLARATION> {
public:

    using SyntaxNode<Kind::TYPE_ALIAS_DECLARATION>::SyntaxNode;
};

}

#endif
