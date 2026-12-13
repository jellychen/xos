/**
 * @file ir-jsdoc-signature.h
 * @brief Generated JSDocSignature production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_SIGNATURE_H
#define TSCC_AST_NODES_IR_JSDOC_SIGNATURE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Records the documented parameters and result of a callable.
 */
class JSDocSignature final : public SyntaxNode<Kind::JSDOC_SIGNATURE> {
public:

    using SyntaxNode<Kind::JSDOC_SIGNATURE>::SyntaxNode;
};

}

#endif
