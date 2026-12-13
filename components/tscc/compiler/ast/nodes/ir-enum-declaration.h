/**
 * @file ir-enum-declaration.h
 * @brief Generated EnumDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_ENUM_DECLARATION_H
#define TSCC_AST_NODES_IR_ENUM_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Groups named constants and their optional explicit values.
 */
class EnumDeclaration final : public SyntaxNode<Kind::ENUM_DECLARATION> {
public:

    using SyntaxNode<Kind::ENUM_DECLARATION>::SyntaxNode;
};

}

#endif
