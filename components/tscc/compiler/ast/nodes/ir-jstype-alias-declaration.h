/**
 * @file ir-jstype-alias-declaration.h
 * @brief Generated JSTypeAliasDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSTYPE_ALIAS_DECLARATION_H
#define TSCC_AST_NODES_IR_JSTYPE_ALIAS_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Represents a JavaScript type alias inferred from documentation.
 */
class JSTypeAliasDeclaration final : public SyntaxNode<Kind::JSTYPE_ALIAS_DECLARATION> {
public:

    using SyntaxNode<Kind::JSTYPE_ALIAS_DECLARATION>::SyntaxNode;
};

}

#endif
