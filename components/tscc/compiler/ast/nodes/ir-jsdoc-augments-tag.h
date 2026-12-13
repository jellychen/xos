/**
 * @file ir-jsdoc-augments-tag.h
 * @brief Generated JSDocAugmentsTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_AUGMENTS_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_AUGMENTS_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Names a documented base class for inheritance checking.
 */
class JSDocAugmentsTag final : public SyntaxNode<Kind::JSDOC_AUGMENTS_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_AUGMENTS_TAG>::SyntaxNode;
};

}

#endif
