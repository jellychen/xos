/**
 * @file ir-parameter.h
 * @brief Generated Parameter production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_PARAMETER_H
#define TSCC_AST_NODES_IR_PARAMETER_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Binds an argument to a local name or pattern and describes defaults and rest arguments.
 */
class Parameter final : public SyntaxNode<Kind::PARAMETER> {
public:

    using SyntaxNode<Kind::PARAMETER>::SyntaxNode;
};

}

#endif
