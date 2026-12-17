/**
 * @file tree-node.h
 * @brief Tree node for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_AABB_TREE_NODE_H
#define TS_BASE_MATH_SPATIAL_AABB_TREE_NODE_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "box.h"

namespace XOS::TS::Math3D::AABB {

#define TS_AABB_TREE_HAS_FREE_MARKER 0

/**
 * @brief Tree node for geometry.
 */
class TreeNode final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Index of the nil tree node.
     */
    const static int32_t nil_tree_node_index_ = -1;

    /**
     * @brief Initializes the tree node with its default state.
     */
    TreeNode() = default;

    /**
     * @brief Parent.
     */
    int32_t parent_ = nil_tree_node_index_;

    /**
     * @brief AABB.
     */
    Box aabb_;

    /**
     * @brief Child indices for a branch or the application payload for a leaf.
     */
    union {
        /**
         * @brief Children.
         */
        int32_t children_[2];

        /**
         * @brief Groups the named components of the same stored value.
         */
        struct {
            /**
             * @brief Numeric handle or borrowed application data for this leaf.
             */
            union {
                /**
                 * @brief Handle to the referenced resource.
                 */
                long handle_;

                /**
                 * @brief Pointer to the user data.
                 */
                void* user_data_;
            };
        };
    };

#if TS_AABB_TREE_HAS_FREE_MARKER

    /**
     * @brief Flag controlling free.
     */
    bool free_ = false;
#endif

    /**
     * @brief Vertical extent.
     */
    int32_t height_ = -1;

    /**
     * @brief Tests whether the tree node is leaf.
     * @return True when the tree node is leaf.
     */
    bool IsLeaf() const;
};

}

#endif
