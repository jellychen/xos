/**
 * @file sp-named-imports.cc
 * @brief NamedImports recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the NamedImports production.
 * @code
 * <NamedImports> ::= "{" <ImportList> "}"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::NamedImports() {
    auto* node = Begin(K::NAMED_IMPORTS);
    Expect(K::OPEN_BRACE_TOKEN);
    ImportList(node);
    Expect(K::CLOSE_BRACE_TOKEN);
    return Finish(node);
}

}
