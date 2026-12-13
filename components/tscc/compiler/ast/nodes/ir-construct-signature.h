/**
 * @file ir-construct-signature.h
 * @brief Generated ConstructSignature production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_CONSTRUCT_SIGNATURE_H
#define TSCC_AST_NODES_IR_CONSTRUCT_SIGNATURE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Describes a constructible value and the resulting instance type.
 */
class ConstructSignature final : public SyntaxNode<Kind::CONSTRUCT_SIGNATURE> {
public:

    using SyntaxNode<Kind::CONSTRUCT_SIGNATURE>::SyntaxNode;
};

}

#endif
