/**
 * @file opt-dead-code.cc
 * @brief Prunes unreachable statement suffixes from ordinary compound scopes.
 */

#include "opt-dead-code.h"
#include "opt-traversal.h"
#include "../ast/ir-aggregate.h"
#include "../ast/ir-branch.h"
#include "../ast/ir-selection.h"
#include <cassert>

namespace GLSL {

namespace {

/**
 * @brief Checks whether a branch prevents execution from reaching its next sibling.
 * @param branch Branch to classify.
 * @return True for jumps and invocation termination.
 */
bool IsExit(const IrBranch& branch) noexcept {
    using O = IrOperatorKind;
    switch (branch.flow_op_) {
    case O::EOpReturn:
    case O::EOpBreak:
    case O::EOpContinue:
    case O::EOpKill:
    case O::EOpTerminateInvocation:
    case O::EOpTerminateRayNV:
    case O::EOpTerminateRayKHR:
    case O::EOpIgnoreIntersectionNV:
    case O::EOpIgnoreIntersectionKHR: return true;
    default:                          return false;
    }
}

/**
 * @brief Tests whether a statement exits on every path without recursive analysis.
 * @param statement Statement after its nested blocks have been pruned.
 * @return True when its following sibling is unreachable.
 */
bool ExitsScope(const IrNode& statement) noexcept {
    using R    = IrChildRole;
    auto* node = &statement;
    while (node != nullptr) {
        if (const auto* branch = node->As<IrBranch>(); branch != nullptr) {
            if (!IsExit(*branch)) {
                return false;
            }
            // Walk back to the nearest true arm whose matching false arm still needs checking.
            while (node != &statement && node->GetRole() != R::TRUE_BLOCK) {
                node = node->GetParent();
            }
            if (node == &statement) {
                return true;
            }
            node = node->GetParent()->GetChild(R::FALSE_BLOCK);
            continue;
        }
        if (const auto* selection = node->As<IrSelection>();
            selection != nullptr && selection->type_.basic_type_ == IrBasicType::EbtVoid) {
            node = selection->GetChild(R::TRUE_BLOCK);
            continue;
        }
        if (const auto* block = node->As<IrAggregate>();
            block != nullptr && block->syntax_ == IrSyntaxKind::COMPOUND_STATEMENT) {
            node = block->GetLastChild();
            continue;
        }
        return false;
    }

    return false;
}

}

/**
 * @brief Drops consecutive unreachable statements while preserving switch label entry points.
 * @param root Mutable AST.
 * @param arena Shared AST pool. Unlinked statements are reclaimed on reset.
 * @return Original root with unreachable suffixes detached.
 */
IrNode* OptDeadCode::Run(IrNode& root, IrArena&) const {
    if (root.MayHaveSharedChildren()) {
        return &root;
    }

    return OptPostOrder(root, [](IrNode& node) -> IrNode* {
        auto* block = node.As<IrAggregate>();
        if (block == nullptr || block->syntax_ != IrSyntaxKind::COMPOUND_STATEMENT ||
            (node.GetParent() != nullptr && node.GetParent()->GetKind() == IrNodeKind::SWITCH)) {
            return &node;
        }

        for (auto* child = block->GetChild(); child != nullptr && child->GetSibling() != nullptr;
             child       = child->GetSibling()) {
            if (ExitsScope(*child)) {
                const bool removed = block->RemoveChildrenAfter(*child);
                assert(removed);
                (void)removed;
                break;
            }
        }

        return &node;
    });
}

}
