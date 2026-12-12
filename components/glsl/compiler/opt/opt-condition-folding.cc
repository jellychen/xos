/**
 * @file opt-condition-folding.cc
 * @brief Folds compile-time control flow while retaining the selected statement's scope.
 */

#include "opt-condition-folding.h"
#include "opt-traversal.h"
#include "../ast/ir-aggregate.h"
#include "../ast/ir-arena.h"
#include "../ast/ir-constant-union.h"
#include "../ast/ir-loop.h"
#include "../ast/ir-selection.h"
#include <cassert>

namespace GLSL {

namespace {

/**
 * @brief Reads a scalar Boolean whose value is known at compile time.
 * @param node Resolved condition or null.
 * @return Borrowed Boolean payload, or null for runtime and specialization conditions.
 */
const bool* ReadBoolean(const IrNode* node) noexcept {
    const auto* value = node == nullptr ? nullptr : node->As<IrConstantUnion>();
    if (value == nullptr || value->type_.basic_type_ != IrBasicType::EbtBool ||
        value->type_.vector1_ || value->type_.vector_size_ != 1 ||
        value->type_.array_sizes_ != nullptr || value->type_.qualifier_.spec_constant_ ||
        value->const_array_.Size() != 1) {
        return nullptr;
    }

    return std::get_if<bool>(&value->const_array_[0].GetValue());
}

/**
 * @brief Checks that bypassing a typed selection retains its result shape and decorations.
 * @param selection Original result type.
 * @param chosen Type of the retained expression.
 * @return True if no result conversion or specialization metadata would be lost.
 */
bool CanUseArm(const IrType& selection, const IrType& chosen) noexcept {
    const auto& a = selection.qualifier_;
    const auto& b = chosen.qualifier_;
    return !a.spec_constant_ && !b.spec_constant_ && a.precision_ == b.precision_ &&
           a.no_contraction_ == b.no_contraction_ && a.non_uniform_ == b.non_uniform_ &&
           selection.basic_type_ == chosen.basic_type_ &&
           selection.vector_size_ == chosen.vector_size_ && selection.vector1_ == chosen.vector1_ &&
           selection.matrix_cols_ == chosen.matrix_cols_ &&
           selection.matrix_rows_ == chosen.matrix_rows_ && selection.array_sizes_ == nullptr &&
           chosen.array_sizes_ == nullptr && selection.structure_ == nullptr &&
           chosen.structure_ == nullptr && selection.referent_type_ == nullptr &&
           chosen.referent_type_ == nullptr && selection.type_parameters_ == nullptr &&
           chosen.type_parameters_ == nullptr && selection.spirv_type_ == nullptr &&
           chosen.spirv_type_ == nullptr && selection.basic_type_ >= IrBasicType::EbtFloat &&
           selection.basic_type_ <= IrBasicType::EbtBool;
}

/**
 * @brief Repositions one statement or expression without changing its incoming role.
 * @param old Original tree position.
 * @param replacement Detached replacement.
 * @return Replacement in the same position.
 */
IrNode* Replace(IrNode& old, IrNode& replacement) {
    if (auto* parent = old.GetParent(); parent != nullptr) {
        if (!parent->ReplaceChild(old, replacement)) {
            return &old;
        }
    }

    return &replacement;
}

/**
 * @brief Creates an empty statement with the source range of the removed control flow.
 * @param old Original statement.
 * @param arena Storage shared by the AST.
 * @return Detached empty statement.
 */
IrNode& Empty(const IrNode& old, IrArena& arena) {
    auto& empty     = *arena.Make<IrAggregate>();
    empty.syntax_   = IrSyntaxKind::EMPTY_STATEMENT;
    empty.location_ = old.location_;
    empty.span_     = old.span_;
    return empty;
}

/**
 * @brief Replaces a constant if or ternary with its one evaluated arm.
 * @param selection Candidate selection.
 * @param arena Storage for an empty statement or scope when needed.
 * @return Retained selection or replacement.
 */
IrNode* FoldSelection(IrSelection& selection, IrArena& arena) {
    using R               = IrChildRole;
    using S               = IrSyntaxKind;
    const auto* condition = ReadBoolean(selection.GetChildTarget(R::CONDITION));
    if (condition == nullptr || !selection.short_circuit_) {
        return &selection;
    }

    const auto role      = *condition ? R::TRUE_BLOCK : R::FALSE_BLOCK;
    auto*      chosen    = selection.GetChild(role);
    const bool statement = selection.type_.basic_type_ == IrBasicType::EbtVoid;
    if (chosen == nullptr) {
        return statement ? Replace(selection, Empty(selection, arena)) : &selection;
    }
    if (!statement &&
        (!chosen->IsTyped() || !CanUseArm(selection.type_, static_cast<IrTyped&>(*chosen).type_))) {
        return &selection;
    }

    // An unbraced declaration originally lives in the arm's implicit scope.
    const auto*  aggregate = chosen->As<IrAggregate>();
    IrAggregate* scope     = nullptr;
    if (statement && aggregate != nullptr &&
        (aggregate->syntax_ == S::VARIABLE_DECLARATION ||
         aggregate->syntax_ == S::ATTRIBUTE_LIST)) {
        scope            = arena.Make<IrAggregate>(IrOperatorKind::EOpScope);
        scope->syntax_   = S::COMPOUND_STATEMENT;
        scope->location_ = chosen->location_;
        scope->span_     = chosen->span_;
    }
    const bool detached = selection.RemoveChild(*chosen);
    assert(detached);
    (void)detached;
    auto* original = chosen;
    if (scope != nullptr) {
        const bool attached = scope->AppendChild(*chosen);
        assert(attached);
        (void)attached;
        chosen = scope;
    }

    auto* result = Replace(selection, *chosen);
    if (result == &selection) {
        if (scope != nullptr) {
            const bool removed = scope->RemoveChild(*original);
            assert(removed);
            (void)removed;
        }
        const bool restored = selection.AppendChild(*original, role);
        assert(restored);
        (void)restored;
    }

    return result;
}

/**
 * @brief Simplifies a pre-test loop whose first condition is constant.
 * @param loop Candidate loop.
 * @param arena Storage for an empty while statement.
 * @return Loop, empty statement, or enclosing for scope after dropping its loop child.
 */
IrNode* FoldLoop(IrLoop& loop, IrArena& arena) {
    using R               = IrChildRole;
    auto*       entry     = loop.GetChild(R::CONDITION);
    const auto* condition = ReadBoolean(entry);
    if (condition == nullptr || !loop.first_) {
        return &loop;
    }
    if (*condition) {
        const bool removed = loop.RemoveChild(*entry);
        assert(removed);
        (void)removed;
        return &loop;
    }

    auto* parent = loop.GetParent();
    auto* scope  = parent == nullptr ? nullptr : parent->As<IrAggregate>();
    if (scope != nullptr && scope->syntax_ == IrSyntaxKind::FOR_STATEMENT) {
        // The initializer still executes once and its declarations stay inside the for scope.
        const bool removed = scope->RemoveChild(loop);
        assert(removed);
        (void)removed;
        scope->syntax_ = IrSyntaxKind::COMPOUND_STATEMENT;
        scope->op_     = IrOperatorKind::EOpScope;
        return &loop;
    }

    return Replace(loop, Empty(loop, arena));
}

}

/**
 * @brief Applies constant control-flow rewrites bottom-up using the intrusive links.
 * @param root Original tree root.
 * @param arena Pool for synthesized statements.
 * @return Result of rewriting the root.
 */
IrNode* OptConditionFolding::Run(IrNode& root, IrArena& arena) const {
    if (root.MayHaveSharedChildren()) {
        return &root;
    }

    return OptPostOrder(root, [&](IrNode& node) -> IrNode* {
        if (auto* selection = node.As<IrSelection>(); selection != nullptr) {
            return FoldSelection(*selection, arena);
        }
        if (auto* loop = node.As<IrLoop>(); loop != nullptr) {
            return FoldLoop(*loop, arena);
        }
        return &node;
    });
}

}
