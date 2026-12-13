/**
 * @file ir-index-signature.h
 * @brief Generated IndexSignature production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_INDEX_SIGNATURE_H
#define TSCC_AST_NODES_IR_INDEX_SIGNATURE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Specifies the value type for a family of property keys.
 */
class IndexSignature final : public SyntaxNode<Kind::INDEX_SIGNATURE> {
public:

    using SyntaxNode<Kind::INDEX_SIGNATURE>::SyntaxNode;
};

}

#endif
