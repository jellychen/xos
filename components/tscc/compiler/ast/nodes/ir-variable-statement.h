/**
 * @file ir-variable-statement.h
 * @brief Generated VariableStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_VARIABLE_STATEMENT_H
#define TSCC_AST_NODES_IR_VARIABLE_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Introduces bindings, evaluating initializers from left to right.
 */
class VariableStatement final : public SyntaxNode<Kind::VARIABLE_STATEMENT> {
public:

    using SyntaxNode<Kind::VARIABLE_STATEMENT>::SyntaxNode;
};

}

#endif
