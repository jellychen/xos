/**
 * @file ir-property-declaration.h
 * @brief Generated PropertyDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_PROPERTY_DECLARATION_H
#define TSCC_AST_NODES_IR_PROPERTY_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Declares a field and its optional class or instance initializer.
 */
class PropertyDeclaration final : public SyntaxNode<Kind::PROPERTY_DECLARATION> {
public:

    using SyntaxNode<Kind::PROPERTY_DECLARATION>::SyntaxNode;
};

}

#endif
