/**
 * @file ir-jsdoc-overload-tag.h
 * @brief Generated JSDocOverloadTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_OVERLOAD_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_OVERLOAD_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Introduces an alternative documented call signature.
 */
class JSDocOverloadTag final : public SyntaxNode<Kind::JSDOC_OVERLOAD_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_OVERLOAD_TAG>::SyntaxNode;
};

}

#endif
