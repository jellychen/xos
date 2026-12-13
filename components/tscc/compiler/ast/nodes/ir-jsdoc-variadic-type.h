/**
 * @file ir-jsdoc-variadic-type.h
 * @brief Generated JSDocVariadicType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_VARIADIC_TYPE_H
#define TSCC_AST_NODES_IR_JSDOC_VARIADIC_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Collects repeated arguments of the documented element type.
 */
class JSDocVariadicType final : public SyntaxNode<Kind::JSDOC_VARIADIC_TYPE> {
public:

    using SyntaxNode<Kind::JSDOC_VARIADIC_TYPE>::SyntaxNode;
};

}

#endif
