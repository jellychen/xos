/**
 * @file ir-jsdoc-template-tag.h
 * @brief Generated JSDocTemplateTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_TEMPLATE_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_TEMPLATE_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Introduces documented generic parameters and optional bounds.
 */
class JSDocTemplateTag final : public SyntaxNode<Kind::JSDOC_TEMPLATE_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_TEMPLATE_TAG>::SyntaxNode;
};

}

#endif
