/**
 * @file sp-named-exports.cc
 * @brief NamedExports recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the NamedExports production.
 * @code
 * <NamedExports> ::= "{" <ExportList> "}"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::NamedExports() {
    auto* node = Begin(K::NAMED_EXPORTS);
    Expect(K::OPEN_BRACE_TOKEN);
    ExportList(node);
    Expect(K::CLOSE_BRACE_TOKEN);
    return Finish(node);
}

}
