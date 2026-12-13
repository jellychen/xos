/**
 * @file ir-jsdoc-type-literal.h
 * @brief Generated JSDocTypeLiteral production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_TYPE_LITERAL_H
#define TSCC_AST_NODES_IR_JSDOC_TYPE_LITERAL_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Combines documented properties into a structural object type.
 */
class JSDocTypeLiteral final : public SyntaxNode<Kind::JSDOC_TYPE_LITERAL> {
public:

    using SyntaxNode<Kind::JSDOC_TYPE_LITERAL>::SyntaxNode;
};

}

#endif
