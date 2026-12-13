/**
 * @file sp-namespace-import.cc
 * @brief NamespaceImport recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the NamespaceImport production.
 * @code
 * <NamespaceImport> ::= "*" "as" <Identifier>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::NamespaceImport() {
    auto* node = Begin(K::NAMESPACE_IMPORT);
    ++index_;
    Expect(K::AS_KEYWORD);
    Add(node,
        Peek().kind_ >= K::BREAK_KEYWORD && Peek().kind_ < K::IMPLEMENTS_KEYWORD ? Missing(1359)
                                                                                 : Name());
    return Finish(node);
}

}
