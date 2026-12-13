/**
 * @file ir-jsdoc-typedef-tag.h
 * @brief Generated JSDocTypedefTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_TYPEDEF_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_TYPEDEF_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Creates a reusable type name from a documentation comment.
 */
class JSDocTypedefTag final : public SyntaxNode<Kind::JSDOC_TYPEDEF_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_TYPEDEF_TAG>::SyntaxNode;
};

}

#endif
