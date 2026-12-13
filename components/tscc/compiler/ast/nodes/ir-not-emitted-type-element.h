/**
 * @file ir-not-emitted-type-element.h
 * @brief Generated NotEmittedTypeElement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_NOT_EMITTED_TYPE_ELEMENT_H
#define TSCC_AST_NODES_IR_NOT_EMITTED_TYPE_ELEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Keeps source metadata for a type member omitted during emission.
 */
class NotEmittedTypeElement final : public SyntaxNode<Kind::NOT_EMITTED_TYPE_ELEMENT> {
public:

    using SyntaxNode<Kind::NOT_EMITTED_TYPE_ELEMENT>::SyntaxNode;
};

}

#endif
