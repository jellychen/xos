/**
 * @file ir-union-type.h
 * @brief Generated UnionType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_UNION_TYPE_H
#define TSCC_AST_NODES_IR_UNION_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Accepts values assignable to at least one constituent type.
 */
class UnionType final : public SyntaxNode<Kind::UNION_TYPE> {
public:

    using SyntaxNode<Kind::UNION_TYPE>::SyntaxNode;
};

}

#endif
