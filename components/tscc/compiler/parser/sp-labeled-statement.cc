/**
 * @file sp-labeled-statement.cc
 * @brief LabeledStatement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the LabeledStatement production.
 * @code
 * <LabeledStatement> ::= <Identifier> ":" <Statement>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::LabeledStatement() {
    auto* node = Begin(K::LABELED_STATEMENT);
    Add(node, At(K::COLON_TOKEN) ? Missing(1109) : Name());
    Expect(K::COLON_TOKEN);
    Add(node, Statement());
    return Finish(node);
}

}
