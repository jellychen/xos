/**
 * @file sp-switch-statement.cc
 * @brief SwitchStatement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the SwitchStatement production.
 * @code
 * <SwitchStatement> ::= "switch" "(" <Expression> ")" <CaseBlock>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::SwitchStatement() {
    auto* node = Begin(K::SWITCH_STATEMENT);
    ++index_;
    Expect(K::OPEN_PAREN_TOKEN);
    Add(node, Expression());
    Expect(K::CLOSE_PAREN_TOKEN);
    Add(node, CaseBlock());
    return Finish(node);
}

}
