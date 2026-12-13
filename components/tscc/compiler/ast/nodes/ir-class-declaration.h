/**
 * @file ir-class-declaration.h
 * @brief Generated ClassDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_CLASS_DECLARATION_H
#define TSCC_AST_NODES_IR_CLASS_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Introduces a constructor value and the instance type described by its members.
 */
class ClassDeclaration final : public SyntaxNode<Kind::CLASS_DECLARATION> {
public:

    using SyntaxNode<Kind::CLASS_DECLARATION>::SyntaxNode;
};

}

#endif
