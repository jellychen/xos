/**
 * @file sp-import-attributes.cc
 * @brief ImportAttributes recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ImportAttributes production.
 * @code
 * <ImportAttributes> ::= "with" "{" <AttributeList> "}"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ImportAttributes() {
    auto* node = Begin(K::IMPORT_ATTRIBUTES);
    if (At(K::ASSERT_KEYWORD)) {
        Error(2880);
    }
    ++index_;
    Expect(K::OPEN_BRACE_TOKEN);
    AttributeList(node);
    Expect(K::CLOSE_BRACE_TOKEN);
    return Finish(node);
}

}
