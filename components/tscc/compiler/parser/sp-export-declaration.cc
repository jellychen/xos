/**
 * @file sp-export-declaration.cc
 * @brief ExportDeclaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ExportDeclaration production.
 * @code
 * <ExportDeclaration> ::= "export" <NamedExports> <Semi>
 *     | "export" <NamedExports> "from" <StringLiteral> <OptionalAttributes> <Semi>
 *     | "export" <NamespaceExport> "from" <StringLiteral> <OptionalAttributes> <Semi>
 *     | "export" "*" "from" <StringLiteral> <OptionalAttributes> <Semi>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::ExportDeclaration(Node* node) {
    arena_.Resolve(node, K::EXPORT_DECLARATION);
    ++index_;
    Take(K::TYPE_KEYWORD);

    const auto outer = flags_;
    flags_ |= Flags::kAwaitContext;
    if (At(K::ASTERISK_TOKEN)) {
        if (Peek(1).kind_ == K::AS_KEYWORD) {
            Add(node, NamespaceExport());
        } else {
            ++index_;
        }
    } else {
        Add(node, NamedExports());
    }
    if (Take(K::FROM_KEYWORD)) {
        Add(node, At(K::STRING_LITERAL) ? Leaf() : Expression());
    }
    OptionalAttributes(node);
    flags_ = outer;
    Semi();
    return Finish(node);
}

}
