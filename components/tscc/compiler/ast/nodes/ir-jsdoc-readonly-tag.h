/**
 * @file ir-jsdoc-readonly-tag.h
 * @brief Generated JSDocReadonlyTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_READONLY_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_READONLY_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Marks a documented property as immutable after initialization.
 */
class JSDocReadonlyTag final : public SyntaxNode<Kind::JSDOC_READONLY_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_READONLY_TAG>::SyntaxNode;
};

}

#endif
