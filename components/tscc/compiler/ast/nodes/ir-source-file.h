/**
 * @file ir-source-file.h
 * @brief Generated SourceFile production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_SOURCE_FILE_H
#define TSCC_AST_NODES_IR_SOURCE_FILE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Owns the file's ordered statements and the EOF token, including trailing trivia.
 */
class SourceFile final : public SyntaxNode<Kind::SOURCE_FILE> {
public:

    using SyntaxNode<Kind::SOURCE_FILE>::SyntaxNode;
};

}

#endif
