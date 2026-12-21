/**
 * @file tree-edit.h
 * @brief Declares the operations accepted by a TreeView edit batch.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_EDIT_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_EDIT_H

#include "tree-node.h"

#include <optional>
#include <span>

namespace XOS::UI {

/**
 * @brief Insertion position relative to an existing node.
 */
enum class TreePlacement {
    /**
     * @brief Insert before the target at the same level.
     */
    BEFORE,

    /**
     * @brief Insert as the last child of the target.
     */
    INSIDE,

    /**
     * @brief Insert after the target's whole subtree at the same level.
     */
    AFTER,
};

/**
 * @brief One operation, resolved in order against the temporary topology of a batch.
 */
struct TreeEdit {
    /**
     * @brief The operation performed by an edit.
     */
    enum class Kind {
        /**
         * @brief Insert a preorder forest at the specified location.
         */
        INSERT,

        /**
         * @brief Remove the target and its descendants.
         */
        REMOVE,

        /**
         * @brief Remove every descendant while keeping the target itself.
         */
        CLEAR_CHILDREN,

        /**
         * @brief Replace the target and its descendants with a preorder forest.
         */
        REPLACE,

        /**
         * @brief Move an existing subtree to the specified location.
         */
        MOVE,
    };

    /**
     * @brief Operation type.
     */
    Kind kind_;

    /**
     * @brief Target ID. For insertion and move, empty appends at the root level.
     */
    std::optional<std::uint64_t> target_;

    /**
     * @brief Location relative to the target for insertion and move.
     */
    TreePlacement placement_ = TreePlacement::INSIDE;

    /**
     * @brief Node to move. Used only for MOVE.
     */
    std::uint64_t source_ = 0;

    /**
     * @brief Borrowed preorder forest with relative depth zero for each root.
     */
    std::span<const TreeNode> nodes_;

    /**
     * @brief Open the target after inserting or moving into it.
     */
    bool expand_target_ = false;
};

}

#endif
