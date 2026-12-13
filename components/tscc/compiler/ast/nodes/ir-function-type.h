/**
 * @file ir-function-type.h
 * @brief Generated FunctionType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_FUNCTION_TYPE_H
#define TSCC_AST_NODES_IR_FUNCTION_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Describes a callable value through its parameters and result type.
 */
class FunctionType final : public SyntaxNode<Kind::FUNCTION_TYPE> {
public:

    using SyntaxNode<Kind::FUNCTION_TYPE>::SyntaxNode;
};

}

#endif
