/**
 * @file ir-call-signature.h
 * @brief Generated CallSignature production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_CALL_SIGNATURE_H
#define TSCC_AST_NODES_IR_CALL_SIGNATURE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Describes how a value can be called and what the call returns.
 */
class CallSignature final : public SyntaxNode<Kind::CALL_SIGNATURE> {
public:

    using SyntaxNode<Kind::CALL_SIGNATURE>::SyntaxNode;
};

}

#endif
