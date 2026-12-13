/**
 * @file ir-jsdoc-type-expression.h
 * @brief Generated JSDocTypeExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_TYPE_EXPRESSION_H
#define TSCC_AST_NODES_IR_JSDOC_TYPE_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Wraps a braced documentation type for the checker.
 */
class JSDocTypeExpression final : public SyntaxNode<Kind::JSDOC_TYPE_EXPRESSION> {
public:

    using SyntaxNode<Kind::JSDOC_TYPE_EXPRESSION>::SyntaxNode;
};

}

#endif
