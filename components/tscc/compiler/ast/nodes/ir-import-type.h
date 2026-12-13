/**
 * @file ir-import-type.h
 * @brief Generated ImportType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_IMPORT_TYPE_H
#define TSCC_AST_NODES_IR_IMPORT_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Refers to a type exported by another module without a runtime import.
 */
class ImportType final : public SyntaxNode<Kind::IMPORT_TYPE> {
public:

    using SyntaxNode<Kind::IMPORT_TYPE>::SyntaxNode;
};

}

#endif
