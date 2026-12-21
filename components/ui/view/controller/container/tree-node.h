/**
 * @file tree-node.h
 * @brief Describes a logical node in a virtual tree snapshot.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_NODE_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_NODE_H

#include <cstdint>

namespace XOS::UI {

/**
 * @brief A node in preorder. Its label and application data live outside the tree.
 */
struct TreeNode {
    /**
     * @brief Unique application identifier. Zero is valid.
     */
    std::uint64_t id_;

    /**
     * @brief Zero-based nesting depth. A child follows its parent at one greater depth.
     */
    std::uint32_t depth_;

    /**
     * @brief Initial disclosure state when the node has children.
     */
    bool expanded_ = false;

    /**
     * @brief Whether the row accepts selection, activation, disclosure input and dropping.
     */
    bool enabled_ = true;

    /**
     * @brief Show disclosure before children are provided by the application.
     */
    bool expandable_ = false;
};

}

#endif
