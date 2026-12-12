/**
 * @file sp-switch-statement.cc
 * @brief Parses switch expression and case/default labels in their source order.
 */

#include "sp-state.h"

namespace GLSL {

namespace {

/**
 * @brief Checks whether a case's statement contributes an executable AST node.
 * @param statement Parsed statement including declarations and empty statements.
 * @return Whether the statement prevents an implicit break after the final label.
 */
bool HasSwitchStatement(const IrNode& statement) noexcept {
    using S               = IrSyntaxKind;
    const auto* aggregate = statement.As<IrAggregate>();
    if (aggregate == nullptr) {
        return true;
    }
    switch (aggregate->syntax_) {
    case S::EMPTY_STATEMENT:
    case S::PRECISION_DECLARATION:
    case S::QUALIFIER_DECLARATION: return false;
    case S::COMPOUND_STATEMENT:
    case S::ATTRIBUTE_LIST:
        for (auto* child = aggregate->GetChild(); child != nullptr; child = child->GetSibling()) {
            if (HasSwitchStatement(*child)) {
                return true;
            }
        }
        return false;
    case S::ATTRIBUTE: return false;
    case S::VARIABLE_DECLARATION:
        for (auto* declarator = aggregate->GetChild()->GetSibling(); declarator != nullptr;
             declarator       = declarator->GetSibling()) {
            const auto* symbol = declarator->GetChild()->As<IrSymbol>();
            if (symbol == nullptr || symbol->const_array_.Size() != 0 ||
                symbol->const_subtree_ != nullptr) {
                continue;
            }
            for (auto* child = symbol->GetSibling(); child != nullptr;
                 child       = child->GetSibling()) {
                const auto* syntax = child->As<IrAggregate>();
                if (syntax == nullptr || syntax->syntax_ != S::ARRAY_DIMENSION) {
                    return true;
                }
            }
        }
        return false;
    default: return true;
    }
}

}

/**
 * @brief Retains each case as a branch in the containing switch's direct statement sequence.
 * @return Switch with typed condition and a compound body, or the expression for an empty switch.
 */
IrNode* ParserState::ParseSwitchStatement() {
    using K            = LexTokenKind;
    using O            = IrOperatorKind;
    const auto keyword = Require(K::KW_SWITCH);
    Require(K::LEFT_PAREN);
    auto* condition = ParseExpression();
    Require(K::RIGHT_PAREN);

    const auto open = Require(K::LEFT_BRACE);
    if (Match(K::RIGHT_BRACE)) {
        // The selector can have side effects even if there is no case dispatch.
        return condition;
    }

    auto* scope = PushScope();
    auto* body  = Aggregate(open, IrSyntaxKind::COMPOUND_STATEMENT);
    ++switches_;
    bool default_seen        = false;
    bool label_seen          = false;
    bool pendingLabel        = false;
    bool final_case_has_body = false;
    while (Kind() != K::RIGHT_BRACE) {
        if (Kind() == K::END_OF_INPUT) {
            Fail("Unclosed switch statement", K::RIGHT_BRACE);
        }

        if (Kind() == K::KW_CASE || Kind() == K::KW_DEFAULT) {
            if (Kind() == K::KW_DEFAULT && default_seen) {
                Fail("A switch may have only one default label");
            }

            const auto label  = Take();
            auto*      branch = arena_.Make<IrBranch>();
            Locate(*branch, label);
            if (label.Kind() == K::KW_CASE) {
                branch->flow_op_ = O::EOpCase;
                Attach(*branch, ParseConditional(), IrChildRole::EXPRESSION);
            } else {
                branch->flow_op_ = O::EOpDefault;
                default_seen     = true;
            }

            Require(K::COLON);
            Finish(*branch);
            Attach(*body, branch);
            pendingLabel        = true;
            label_seen          = true;
            final_case_has_body = false;
        } else {
            pendingLabel        = false;
            auto* statement     = ParseStatement();
            final_case_has_body = final_case_has_body || HasSwitchStatement(*statement);
            Attach(*body, statement);
        }
    }

    if (pendingLabel) {
        Fail("A switch label must be followed by a statement");
    }
    Require(K::RIGHT_BRACE);
    Finish(*body);
    --switches_;
    RestoreScope(scope);
    if (!label_seen && !final_case_has_body) {
        return condition;
    }
    if (label_seen && !final_case_has_body) {
        // Some profiles accept a bare final label with a diagnostic. It falls out of the switch.
        auto* exit = arena_.Make<IrBranch>();
        Locate(*exit, keyword);
        exit->flow_op_ = O::EOpBreak;
        Attach(*body, exit);
    }

    auto* result = arena_.Make<IrSwitch>();
    Locate(*result, keyword);
    Finish(*result);
    Attach(*result, condition, IrChildRole::CONDITION);
    Attach(*result, body, IrChildRole::BODY);
    return result;
}

}
