/**
 * @file ir-get-accessor.h
 * @brief Generated GetAccessor production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_GET_ACCESSOR_H
#define TSCC_AST_NODES_IR_GET_ACCESSOR_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Invokes the getter body when the property is read.
 */
class GetAccessor final : public SyntaxNode<Kind::GET_ACCESSOR> {
public:

    using SyntaxNode<Kind::GET_ACCESSOR>::SyntaxNode;
};

}

#endif
