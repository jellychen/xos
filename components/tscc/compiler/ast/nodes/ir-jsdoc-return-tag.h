/**
 * @file ir-jsdoc-return-tag.h
 * @brief Generated JSDocReturnTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_RETURN_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_RETURN_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Specifies the result type of a documented function.
 */
class JSDocReturnTag final : public SyntaxNode<Kind::JSDOC_RETURN_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_RETURN_TAG>::SyntaxNode;
};

}

#endif
