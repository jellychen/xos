/**
 * @file ir-type-literal.h
 * @brief Generated TypeLiteral production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TYPE_LITERAL_H
#define TSCC_AST_NODES_IR_TYPE_LITERAL_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Collects member signatures into an anonymous structural type.
 */
class TypeLiteral final : public SyntaxNode<Kind::TYPE_LITERAL> {
public:

    using SyntaxNode<Kind::TYPE_LITERAL>::SyntaxNode;
};

}

#endif
