/**
 * @file ir-named-imports.h
 * @brief Generated NamedImports production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_NAMED_IMPORTS_H
#define TSCC_AST_NODES_IR_NAMED_IMPORTS_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Groups the explicitly imported bindings of a module.
 */
class NamedImports final : public SyntaxNode<Kind::NAMED_IMPORTS> {
public:

    using SyntaxNode<Kind::NAMED_IMPORTS>::SyntaxNode;
};

}

#endif
