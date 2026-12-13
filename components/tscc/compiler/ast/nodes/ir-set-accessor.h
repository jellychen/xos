/**
 * @file ir-set-accessor.h
 * @brief Generated SetAccessor production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_SET_ACCESSOR_H
#define TSCC_AST_NODES_IR_SET_ACCESSOR_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Receives an assigned property value through the setter parameter.
 */
class SetAccessor final : public SyntaxNode<Kind::SET_ACCESSOR> {
public:

    using SyntaxNode<Kind::SET_ACCESSOR>::SyntaxNode;
};

}

#endif
