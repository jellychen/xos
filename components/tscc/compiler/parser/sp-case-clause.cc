/**
 * @file sp-case-clause.cc
 * @brief CaseClause recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the CaseClause production.
 * @code
 * <CaseClause> ::= "case" <Expression> ":" <Statements>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::CaseClause() {
    auto* node = Begin(K::CASE_CLAUSE);
    ConsumeKeyword();
    Add(node, Expression());
    Expect(K::COLON_TOKEN);
    Statements(node, true);
    return Finish(node);
}

}
