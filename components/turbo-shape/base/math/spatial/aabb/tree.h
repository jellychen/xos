/**
 * @file tree.h
 * @brief Tree for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_AABB_TREE_H
#define TS_BASE_MATH_SPATIAL_AABB_TREE_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "box.h"
#include "tree-node.h"
#include "tree-node-alloctor.h"

namespace XOS::TS::Math3D::AABB {

/**
 * @brief Tree for geometry.
 */
class Tree final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the tree with its default state.
     */
    Tree() = default;

    /**
     * @brief Retrieves the root node.
     * @return Borrowed pointer to the root node, valid while its owner retains the storage.
     */
    TreeNode* GetRootNode() const;

    /**
     * @brief Retrieves the node.
     * @param index Zero-based element index.
     * @return Borrowed pointer to the node, valid while its owner retains the storage.
     */
    TreeNode* GetNode(int32_t index) const;

    /**
     * @brief Inserts the supplied entry into the current collection.
     * @param box Axis-aligned bounds.
     * @param usrData Usr data or null when omitted.
     * @return Computed int32 t.
     */
    int32_t Add(const Box& box, void* usrData = nullptr);

    /**
     * @brief Inserts the supplied entry into the current collection.
     * @param box Axis-aligned bounds.
     * @param handle Handle.
     * @return Computed int32 t.
     */
    int32_t Add(const Box& box, long handle);

    /**
     * @brief Removes the specified entry from the active collection.
     * @param index Zero-based element index.
     */
    void Remove(int32_t index);

    /**
     * @brief Performs the update step for geometry.
     * @param index Zero-based element index.
     * @param box Axis-aligned bounds.
     */
    void Update(int32_t index, const Box& box);

    /**
     * @brief Checks whether the tree contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Calculates the size.
     * @return Computed size t.
     */
    std::size_t CalcSize() const;

private:

    /**
     * @brief Obtains a node from the free list or grows the node storage.
     * @param node Node.
     * @return Alloc node.
     */
    int32_t AllocNode(TreeNode** node);

    /**
     * @brief Returns a node to the reusable free list.
     * @param index Zero-based element index.
     */
    void FreeNode(int32_t index);

    /**
     * @brief Inserts the leaf node.
     * @param index Zero-based element index.
     */
    void InsertLeafNode(int32_t index);

    /**
     * @brief Removes the leaf node.
     * @param index Zero-based element index.
     */
    void RemoveLeafNode(int32_t index);

    /**
     * @brief Performs the tree rotation selected for the supplied subtree.
     * @param index Zero-based element index.
     * @return Balance sub tree at node.
     */
    int32_t BalanceSubTreeAtNode(int32_t index);

    /**
     * @brief Alloctor.
     */
    TreeNodeAlloctor alloctor_;

    /**
     * @brief Index of the root node.
     */
    int32_t root_node_index_ = TreeNode::nil_tree_node_index_;
};

}

#endif
