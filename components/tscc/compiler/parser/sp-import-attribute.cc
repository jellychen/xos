/**
 * @file sp-import-attribute.cc
 * @brief ImportAttribute recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ImportAttribute production.
 * @code
 * <ImportAttribute> ::= <Name> ":" <StringLiteral>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ImportAttribute() {
    auto* node = Begin(K::IMPORT_ATTRIBUTE);
    Add(node, Name());
    Expect(K::COLON_TOKEN);
    Add(node, Assignment());
    return Finish(node);
}

}
