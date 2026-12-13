/**
 * @file ir-import-attributes.h
 * @brief Generated ImportAttributes production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_IMPORT_ATTRIBUTES_H
#define TSCC_AST_NODES_IR_IMPORT_ATTRIBUTES_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Carries metadata that controls module loading.
 */
class ImportAttributes final : public SyntaxNode<Kind::IMPORT_ATTRIBUTES> {
public:

    using SyntaxNode<Kind::IMPORT_ATTRIBUTES>::SyntaxNode;
};

}

#endif
