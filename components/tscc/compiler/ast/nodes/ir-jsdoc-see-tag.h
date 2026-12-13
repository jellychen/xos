/**
 * @file ir-jsdoc-see-tag.h
 * @brief Generated JSDocSeeTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_SEE_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_SEE_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Points readers to a related symbol or reference.
 */
class JSDocSeeTag final : public SyntaxNode<Kind::JSDOC_SEE_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_SEE_TAG>::SyntaxNode;
};

}

#endif
