/**
 * @file ir-jsdoc-override-tag.h
 * @brief Generated JSDocOverrideTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_OVERRIDE_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_OVERRIDE_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Identifies an inherited member replaced by this declaration.
 */
class JSDocOverrideTag final : public SyntaxNode<Kind::JSDOC_OVERRIDE_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_OVERRIDE_TAG>::SyntaxNode;
};

}

#endif
