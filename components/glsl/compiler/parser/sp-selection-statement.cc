/**
 * @file sp-selection-statement.cc
 * @brief Parses if statements with nearest-if else binding.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Parses the nested true statement before deciding which if owns an else clause.
 * @return Selection with a condition and separate true and optional false roles.
 */
IrNode* ParserState::ParseSelectionStatement() {
    using K            = LexTokenKind;
    const auto keyword = Require(K::KW_IF);
    Require(K::LEFT_PAREN);
    auto* condition = ParseExpression();
    Require(K::RIGHT_PAREN);

    auto* scope = PushScope();
    auto* yes   = ParseStatement();
    RestoreScope(scope);

    IrNode* no = nullptr;
    if (Match(K::KW_ELSE)) {
        scope = PushScope();
        no    = ParseStatement();
        RestoreScope(scope);
    }

    auto* selection = arena_.Make<IrSelection>();
    Locate(*selection, keyword);
    Finish(*selection);
    Attach(*selection, condition, IrChildRole::CONDITION);
    Attach(*selection, yes, IrChildRole::TRUE_BLOCK);
    Attach(*selection, no, IrChildRole::FALSE_BLOCK);
    return selection;
}

}
