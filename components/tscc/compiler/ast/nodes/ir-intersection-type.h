/**
 * @file ir-intersection-type.h
 * @brief Generated IntersectionType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_INTERSECTION_TYPE_H
#define TSCC_AST_NODES_IR_INTERSECTION_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Requires values to satisfy every constituent type.
 */
class IntersectionType final : public SyntaxNode<Kind::INTERSECTION_TYPE> {
public:

    using SyntaxNode<Kind::INTERSECTION_TYPE>::SyntaxNode;
};

}

#endif
