/**
 * @file ir-type-parameter.h
 * @brief Generated TypeParameter production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TYPE_PARAMETER_H
#define TSCC_AST_NODES_IR_TYPE_PARAMETER_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Binds a generic type variable with an optional bound and default.
 */
class TypeParameter final : public SyntaxNode<Kind::TYPE_PARAMETER> {
public:

    using SyntaxNode<Kind::TYPE_PARAMETER>::SyntaxNode;
};

}

#endif
