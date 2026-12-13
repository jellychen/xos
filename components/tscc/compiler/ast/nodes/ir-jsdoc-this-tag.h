/**
 * @file ir-jsdoc-this-tag.h
 * @brief Generated JSDocThisTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_THIS_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_THIS_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Specifies the receiver type within a documented function.
 */
class JSDocThisTag final : public SyntaxNode<Kind::JSDOC_THIS_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_THIS_TAG>::SyntaxNode;
};

}

#endif
