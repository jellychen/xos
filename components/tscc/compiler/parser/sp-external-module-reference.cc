/**
 * @file sp-external-module-reference.cc
 * @brief ExternalModuleReference recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ExternalModuleReference production.
 * @code
 * <ExternalModuleReference> ::= "require" "(" <StringLiteral> ")"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ExternalModuleReference() {
    auto* node = Begin(K::EXTERNAL_MODULE_REFERENCE);
    ++index_;
    Expect(K::OPEN_PAREN_TOKEN);
    Add(node, Assignment());
    Expect(K::CLOSE_PAREN_TOKEN);
    return Finish(node);
}

}
