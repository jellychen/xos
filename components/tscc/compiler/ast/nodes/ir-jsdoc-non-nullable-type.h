/**
 * @file ir-jsdoc-non-nullable-type.h
 * @brief Generated JSDocNonNullableType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_NON_NULLABLE_TYPE_H
#define TSCC_AST_NODES_IR_JSDOC_NON_NULLABLE_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Removes null from a documentation type.
 */
class JSDocNonNullableType final : public SyntaxNode<Kind::JSDOC_NON_NULLABLE_TYPE> {
public:

    using SyntaxNode<Kind::JSDOC_NON_NULLABLE_TYPE>::SyntaxNode;
};

}

#endif
