/**
 * @file tree-transaction.h
 * @brief Stages structural edits before publishing one immutable tree snapshot.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_TRANSACTION_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_TRANSACTION_H

#include "tree-edit.h"

#include <vector>

namespace XOS::UI::Detail {

class TreeModel;

/**
 * @brief Apply ordered edits to a logical tree. Invalid batches leave the input untouched.
 * @param model Existing tree, or null for an initially empty forest.
 * @param edits Ordered operations with borrowed input forests.
 * @return New preorder snapshot, or no value for an invalid operation.
 */
[[nodiscard]] std::optional<std::vector<TreeNode>> ApplyTreeEdits(
    const TreeModel*          model,
    std::span<const TreeEdit> edits);

}

#endif
