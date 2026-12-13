/**
 * @file ir-method-signature.h
 * @brief Generated MethodSignature production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_METHOD_SIGNATURE_H
#define TSCC_AST_NODES_IR_METHOD_SIGNATURE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Declares the callable shape of an object member.
 */
class MethodSignature final : public SyntaxNode<Kind::METHOD_SIGNATURE> {
public:

    using SyntaxNode<Kind::METHOD_SIGNATURE>::SyntaxNode;
};

}

#endif
