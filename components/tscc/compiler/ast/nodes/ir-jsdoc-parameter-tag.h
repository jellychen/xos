/**
 * @file ir-jsdoc-parameter-tag.h
 * @brief Generated JSDocParameterTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_PARAMETER_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_PARAMETER_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Associates a parameter name with its documented type and description.
 */
class JSDocParameterTag final : public SyntaxNode<Kind::JSDOC_PARAMETER_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_PARAMETER_TAG>::SyntaxNode;
};

}

#endif
