/**
 * @file ir-tuple-type.h
 * @brief Generated TupleType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TUPLE_TYPE_H
#define TSCC_AST_NODES_IR_TUPLE_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Preserves positional types, optional slots and rest elements.
 */
class TupleType final : public SyntaxNode<Kind::TUPLE_TYPE> {
public:

    using SyntaxNode<Kind::TUPLE_TYPE>::SyntaxNode;
};

}

#endif
