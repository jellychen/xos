/**
 * @file ir-jsdoc-public-tag.h
 * @brief Generated JSDocPublicTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_PUBLIC_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_PUBLIC_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Documents a member as publicly accessible.
 */
class JSDocPublicTag final : public SyntaxNode<Kind::JSDOC_PUBLIC_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_PUBLIC_TAG>::SyntaxNode;
};

}

#endif
