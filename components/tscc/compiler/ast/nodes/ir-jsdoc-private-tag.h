/**
 * @file ir-jsdoc-private-tag.h
 * @brief Generated JSDocPrivateTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_PRIVATE_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_PRIVATE_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Restricts documented access to the containing class.
 */
class JSDocPrivateTag final : public SyntaxNode<Kind::JSDOC_PRIVATE_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_PRIVATE_TAG>::SyntaxNode;
};

}

#endif
