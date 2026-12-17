/**
 * @file tree-node-alloctor.cc
 * @brief Tree node alloctor for geometry primitives.
 */

#include "tree-node-alloctor.h"

namespace XOS::TS::Math3D::AABB {

/**
 * @brief Transfers the tree node alloctor state from another instance.
 * @param other Instance whose contents can be moved.
 */
TreeNodeAlloctor::TreeNodeAlloctor(TreeNodeAlloctor&& other) {
    operator=(std::move(other));
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
TreeNodeAlloctor& TreeNodeAlloctor::operator=(TreeNodeAlloctor&& other) {
    InnerClear();
    segments_       = std::move(other.segments_);
    offset_         = other.offset_;
    free_list_pool_ = std::move(other.free_list_pool_);
    return *this;
}

/**
 * @brief Releases the resources held by this tree node alloctor.
 */
TreeNodeAlloctor::~TreeNodeAlloctor() {
    InnerClear();
}

/**
 * @brief Obtains a node from the free list or grows the node storage.
 * @param node Node.
 * @return Alloc node.
 */
int32_t TreeNodeAlloctor::AllocNode(TreeNode** node) {
    if (!free_list_pool_.empty()) {
        int32_t index = free_list_pool_.top();
        free_list_pool_.pop();
        TreeNode* currentNode = GetNode(index);
        assert(currentNode);

#if TS_AABB_TREE_HAS_FREE_MARKER
        currentNode->free_ = false;
#endif

        if (nullptr != node) {
            *node = currentNode;
        }

        return index;
    }

    if (offset_ >= segments_.size() * segment_node_size_) {
        segments_.emplace_back(new Segment());
    }

    int32_t   index       = offset_++;
    TreeNode* currentNode = GetNode(index);
    assert(currentNode);

#if TS_AABB_TREE_HAS_FREE_MARKER
    currentNode->free_ = false;
#endif

    if (nullptr != node) {
        *node = currentNode;
    }

    return index;
}

/**
 * @brief Returns a node to the reusable free list.
 * @param index Zero-based element index.
 */
void TreeNodeAlloctor::FreeNode(int32_t index) {
    TreeNode* node = GetNode(index);
    assert(node);

#if TS_AABB_TREE_HAS_FREE_MARKER
    assert(!node->free_);
    node->free_ = true;
#endif

    node->parent_      = TreeNode::nil_tree_node_index_;
    node->height_      = -1;
    node->children_[0] = TreeNode::nil_tree_node_index_;
    node->children_[1] = TreeNode::nil_tree_node_index_;
    free_list_pool_.emplace(index);
}

/**
 * @brief Retrieves the node.
 * @param index Zero-based element index.
 * @return Borrowed pointer to the node, valid while its owner retains the storage.
 */
TreeNode* TreeNodeAlloctor::GetNode(int32_t index) const {
    if (index < 0 || index >= segment_node_size_ * segments_.size()) {
        assert(false);
        return nullptr;
    }

    return &(segments_[index / segment_node_size_]->nodes_[index % segment_node_size_]);
}

/**
 * @brief Retrieves the capacity.
 * @return Capacity.
 */
uint32_t TreeNodeAlloctor::GetCapacity() const {
    return segment_node_size_ * segments_.size();
}

/**
 * @brief Performs the inner clear step for geometry.
 */
void TreeNodeAlloctor::InnerClear() {
    while (!free_list_pool_.empty()) {
        free_list_pool_.pop();
    }

    offset_ = 0;

    for (Segment*& segment : segments_) {
        delete segment;
    }
    segments_.clear();
}

/**
 * @brief Accesses the element at the supplied index.
 * @param index Zero-based element index.
 * @return Reference to the indexed element, valid until its storage changes.
 */
TreeNode& TreeNodeAlloctor::operator[](int32_t index) const {
    return *GetNode(index);
}

}
