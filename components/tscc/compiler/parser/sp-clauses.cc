/**
 * @file sp-clauses.cc
 * @brief Clauses recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Clauses production.
 * @code
 * <Clauses> ::= <CaseClause> <Clauses>
 *     | <DefaultClause> <Clauses>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Clauses(Node* node) {
    while (At(K::CASE_KEYWORD) || At(K::DEFAULT_KEYWORD)) {
        Add(node, At(K::CASE_KEYWORD) ? CaseClause() : DefaultClause());
    }
}

}
