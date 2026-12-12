/**
 * @file sp-jump-statement.cc
 * @brief Maps jump syntax to branch operators and verifies the enclosing context.
 */

#include "sp-state.h"
#include "sp-expression-precision.h"

namespace GLSL {

/**
 * @brief Recognizes the jump-statement terminal set without consuming a token.
 * @param kind Candidate keyword.
 * @return Upstream branch operator, or EOpNull for another production.
 */
IrOperatorKind ParserState::BranchOperator(LexTokenKind kind) noexcept {
    using K = LexTokenKind;
    using O = IrOperatorKind;
    switch (kind) {
    case K::KW_CONTINUE:                return O::EOpContinue;
    case K::KW_BREAK:                   return O::EOpBreak;
    case K::KW_RETURN:                  return O::EOpReturn;
    case K::KW_DISCARD:                 return O::EOpKill;
    case K::KW_DEMOTE:                  return O::EOpDemote;
    case K::KW_TERMINATE_INVOCATION:    return O::EOpTerminateInvocation;
    case K::KW_TERMINATE_RAY_EXT:       return O::EOpTerminateRayKHR;
    case K::KW_IGNORE_INTERSECTION_EXT: return O::EOpIgnoreIntersectionKHR;
    default:                            return O::EOpNull;
    }
}

/**
 * @brief Parses return values and validates the lexical nesting of break and continue.
 * @return Branch with its optional value in the EXPRESSION role.
 */
IrNode* ParserState::ParseJumpStatement() {
    using K = LexTokenKind;
    if (Kind() == K::KW_CONTINUE && loops_ == 0) {
        Fail("continue requires an enclosing loop");
    }

    if (Kind() == K::KW_BREAK && loops_ == 0 && switches_ == 0) {
        Fail("break requires an enclosing loop or switch");
    }

    const auto keyword = Take();
    auto*      branch  = arena_.Make<IrBranch>();
    Locate(*branch, keyword);
    branch->flow_op_ = BranchOperator(keyword.Kind());
    if (keyword.Kind() == K::KW_RETURN && Kind() != K::SEMICOLON) {
        auto* value = ParseExpression();
        if (return_type_ != nullptr) {
            value = ConvertInitializer(*value, *return_type_, keyword.extensions_);
            const auto precision = return_type_->qualifier_.precision_;
            if (precision != IrPrecisionQualifier::EpqNone &&
                SpInfersNumericPrecision(value->type_.basic_type_)) {
                SpPropagatePrecision(*value, precision);
            }
        }
        Attach(*branch, value, IrChildRole::EXPRESSION);
    }

    Require(K::SEMICOLON);
    Finish(*branch);
    return branch;
}

}
