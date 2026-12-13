/**
 * @file ir-jsdoc-type-tag.h
 * @brief Generated JSDocTypeTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_TYPE_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_TYPE_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Annotates the static type of a JavaScript declaration.
 */
class JSDocTypeTag final : public SyntaxNode<Kind::JSDOC_TYPE_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_TYPE_TAG>::SyntaxNode;
};

}

#endif
