/**
 * @file tree-node-alloctor.h
 * @brief Tree node alloctor for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_AABB_TREE_NODE_ALLOCTOR_H
#define TS_BASE_MATH_SPATIAL_AABB_TREE_NODE_ALLOCTOR_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "box.h"
#include "tree-node.h"

namespace XOS::TS::Math3D::AABB {

class Tree;

/**
 * @brief Tree node alloctor for geometry.
 */
class TreeNodeAlloctor final : XOS::TS::Base::Noncopyable {
    friend class Tree;

public:

    /**
     * @brief Initializes the tree node alloctor with its default state.
     */
    TreeNodeAlloctor() = default;

    /**
     * @brief Transfers the tree node alloctor state from another instance.
     * @param other Instance whose contents can be moved.
     */
    TreeNodeAlloctor(TreeNodeAlloctor&& other);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    TreeNodeAlloctor& operator=(TreeNodeAlloctor&& other);

    /**
     * @brief Releases the resources held by this tree node alloctor.
     */
    ~TreeNodeAlloctor();

    /**
     * @brief Segment node size.
     */
    const static int32_t segment_node_size_ = 4096;

    /**
     * @brief Segment for geometry.
     */
    struct Segment {
        /**
         * @brief Nodes.
         */
        TreeNode nodes_[segment_node_size_];
    };

    /**
     * @brief Obtains a node from the free list or grows the node storage.
     * @param node Node or null when omitted.
     * @return Alloc node.
     */
    int32_t AllocNode(TreeNode** node = nullptr);

    /**
     * @brief Returns a node to the reusable free list.
     * @param index Zero-based element index.
     */
    void FreeNode(int32_t index);

    /**
     * @brief Retrieves the node.
     * @param index Zero-based element index.
     * @return Borrowed pointer to the node, valid while its owner retains the storage.
     */
    TreeNode* GetNode(int32_t index) const;

    /**
     * @brief Retrieves the capacity.
     * @return Capacity.
     */
    uint32_t GetCapacity() const;

private:

    /**
     * @brief Performs the inner clear step for geometry.
     */
    void InnerClear();

    /**
     * @brief Accesses the element at the supplied index.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    TreeNode& operator[](int32_t index) const;

    /**
     * @brief Segments in storage order.
     */
    std::vector<Segment*> segments_;

    /**
     * @brief Offset from the reference position.
     */
    uint32_t offset_ = 0;

    /**
     * @brief Free list pool.
     */
    std::stack<int32_t> free_list_pool_;
};

}

#endif
