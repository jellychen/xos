/**
 * @file ir-jsdoc-all-type.h
 * @brief Generated JSDocAllType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_ALL_TYPE_H
#define TSCC_AST_NODES_IR_JSDOC_ALL_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Accepts values of any type in a documentation annotation.
 */
class JSDocAllType final : public SyntaxNode<Kind::JSDOC_ALL_TYPE> {
public:

    using SyntaxNode<Kind::JSDOC_ALL_TYPE>::SyntaxNode;
};

}

#endif
