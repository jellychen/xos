/**
 * @file sp-conditional-expression.cc
 * @brief Recognizes the right-associated ternary production with its asymmetric branches.
 */

#include "sp-state.h"
#include "sp-value-type.h"
#include <algorithm>

namespace GLSL {

/**
 * @brief The middle arm admits comma operators. The last arm admits assignments.
 * @param prefix Optional completed first postfix expression from declaration disambiguation.
 * @return Logical expression or a typed selection node.
 */
IrTyped* ParserState::ParseConditional(IrTyped* prefix) {
    auto* condition = ParseBinary(1, prefix);
    if (Kind() != LexTokenKind::QUESTION) {
        return condition;
    }

    const auto question = Take();
    auto*      yes      = ParseExpression();
    Require(LexTokenKind::COLON);
    auto* no = ParseAssignment();
    if (yes->type_.basic_type_ != no->type_.basic_type_) {
        PromoteNumericPair(yes, no, IrOperatorKind::EOpSequence, question.extensions_);
    }
    const bool matching = SpSameValueType(yes->type_, no->type_);
    if (const auto* constant = condition->As<IrConstantUnion>();
        matching && constant != nullptr && constant->const_array_.Size() == 1 &&
        yes->As<IrConstantUnion>() != nullptr && no->As<IrConstantUnion>() != nullptr) {
        if (const auto* value = std::get_if<bool>(&constant->const_array_[0].GetValue())) {
            auto* selected          = *value ? yes : no;
            selected->span_.offset_ = condition->span_.offset_;
            Finish(*selected);
            return selected;
        }
    }

    auto* selection = arena_.Make<IrSelection>();
    Locate(*selection, question);
    selection->span_.offset_ = condition->span_.offset_;
    Finish(*selection);
    if (matching) {
        selection->type_             = yes->type_;
        const auto& test             = condition->type_.qualifier_;
        const auto& a                = yes->type_.qualifier_;
        const auto& b                = no->type_.qualifier_;
        auto&       out              = selection->type_.qualifier_;
        using S                      = IrStorageQualifier;
        out.layout_spec_constant_id_ = IrQualifier{}.layout_spec_constant_id_;
        out.non_uniform_             = false;
        out.precision_               = std::max(a.precision_, b.precision_);
        out.spec_constant_ =
            (test.storage_ == S::EvqConst && SpSpecializationPair(a, b)) ||
            (test.spec_constant_ && a.storage_ == S::EvqConst && b.storage_ == S::EvqConst);
        out.storage_ = out.spec_constant_ ? S::EvqConst : S::EvqTemporary;
    }

    Attach(*selection, condition, IrChildRole::CONDITION);
    Attach(*selection, yes, IrChildRole::TRUE_BLOCK);
    Attach(*selection, no, IrChildRole::FALSE_BLOCK);
    return selection;
}

}
