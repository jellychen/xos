/**
 * @file ir-jsdoc-callback-tag.h
 * @brief Generated JSDocCallbackTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_CALLBACK_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_CALLBACK_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Names a documented function type with a callback signature.
 */
class JSDocCallbackTag final : public SyntaxNode<Kind::JSDOC_CALLBACK_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_CALLBACK_TAG>::SyntaxNode;
};

}

#endif
