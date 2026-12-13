/**
 * @file sp-default-clause.cc
 * @brief DefaultClause recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the DefaultClause production.
 * @code
 * <DefaultClause> ::= "default" ":" <Statements>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::DefaultClause() {
    auto* node = Begin(K::DEFAULT_CLAUSE);
    ConsumeKeyword();
    Expect(K::COLON_TOKEN);
    Statements(node, true);
    return Finish(node);
}

}
