/**
 * @file ir-property-signature.h
 * @brief Generated PropertySignature production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_PROPERTY_SIGNATURE_H
#define TSCC_AST_NODES_IR_PROPERTY_SIGNATURE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Specifies a member type and optionality without allocating storage.
 */
class PropertySignature final : public SyntaxNode<Kind::PROPERTY_SIGNATURE> {
public:

    using SyntaxNode<Kind::PROPERTY_SIGNATURE>::SyntaxNode;
};

}

#endif
