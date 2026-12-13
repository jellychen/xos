/**
 * @file ir-jsdoc-property-tag.h
 * @brief Generated JSDocPropertyTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_PROPERTY_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_PROPERTY_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Defines one property of a documented object type.
 */
class JSDocPropertyTag final : public SyntaxNode<Kind::JSDOC_PROPERTY_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_PROPERTY_TAG>::SyntaxNode;
};

}

#endif
