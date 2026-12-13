/**
 * @file ir-meta-property.h
 * @brief Generated MetaProperty production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_META_PROPERTY_H
#define TSCC_AST_NODES_IR_META_PROPERTY_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Reads the active constructor target or module metadata.
 */
class MetaProperty final : public SyntaxNode<Kind::META_PROPERTY> {
public:

    using SyntaxNode<Kind::META_PROPERTY>::SyntaxNode;
};

}

#endif
