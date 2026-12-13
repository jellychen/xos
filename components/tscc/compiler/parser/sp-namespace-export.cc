/**
 * @file sp-namespace-export.cc
 * @brief NamespaceExport recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the NamespaceExport production.
 * @code
 * <NamespaceExport> ::= "*" "as" <Identifier>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::NamespaceExport() {
    auto* node = Begin(K::NAMESPACE_EXPORT);
    ++index_;
    Expect(K::AS_KEYWORD);
    Add(node, Name());
    return Finish(node);
}

}
