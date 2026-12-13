/**
 * @file sp-import-clause.cc
 * @brief ImportClause recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ImportClause production.
 * @code
 * <ImportClause> ::= <Identifier>
 *     | <NamedImports>
 *     | <NamespaceImport>
 *     | <Identifier> "," <NamedImports>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ImportClause() {
    auto* node = Begin(K::IMPORT_CLAUSE);
    if ((At(K::TYPE_KEYWORD) || (At(K::DEFER_KEYWORD) && !(flags_ & Flags::kJsDoc))) &&
        (Peek(1).kind_ != K::FROM_KEYWORD || Peek(2).kind_ == K::FROM_KEYWORD) &&
        Peek(1).kind_ != K::COMMA_TOKEN) {
        ++index_;
    }
    if (!At(K::OPEN_BRACE_TOKEN) && !At(K::ASTERISK_TOKEN)) {
        Add(node, Name());
        if (!Take(K::COMMA_TOKEN)) {
            return Finish(node);
        }
    }
    if (At(K::ASTERISK_TOKEN)) {
        Add(node, NamespaceImport());
    } else {
        Add(node, NamedImports());
    }
    return Finish(node);
}

}
