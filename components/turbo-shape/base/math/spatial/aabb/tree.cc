/**
 * @file tree.cc
 * @brief Tree for geometry primitives.
 */

#include "tree.h"

namespace XOS::TS::Math3D::AABB {

/**
 * @brief Default box padding.
 */
static float kDefaultBoxPadding = 0.05;

/**
 * @brief Retrieves the root node.
 * @return Borrowed pointer to the root node, valid while its owner retains the storage.
 */
TreeNode* Tree::GetRootNode() const {
    if (root_node_index_ == TreeNode::nil_tree_node_index_) {
        return nullptr;
    }

    return GetNode(root_node_index_);
}

/**
 * @brief Retrieves the node.
 * @param index Zero-based element index.
 * @return Borrowed pointer to the node, valid while its owner retains the storage.
 */
TreeNode* Tree::GetNode(int32_t index) const {
    TreeNode* node = alloctor_.GetNode(index);
#if TS_AABB_TREE_HAS_FREE_MARKER
    if (nullptr != node) {
        assert(!node->free_);
    }
#endif
    return node;
}

/**
 * @brief Inserts the supplied entry into the current collection.
 * @param box Axis-aligned bounds.
 * @param userData User data.
 * @return Computed int32 t.
 */
int32_t Tree::Add(const Box& box, void* userData) {
    TreeNode* node      = nullptr;
    int32_t   nodeIndex = AllocNode(&node);
    assert(nodeIndex >= 0 && nullptr != node);
    node->aabb_      = box.Fat(kDefaultBoxPadding);
    node->height_    = 0;
    node->user_data_ = userData;
    InsertLeafNode(nodeIndex);
    assert(node->IsLeaf());
    return nodeIndex;
}

/**
 * @brief Inserts the supplied entry into the current collection.
 * @param box Axis-aligned bounds.
 * @param handle Handle.
 * @return Computed int32 t.
 */
int32_t Tree::Add(const Box& box, long handle) {
    TreeNode* node      = nullptr;
    int32_t   nodeIndex = AllocNode(&node);
    assert(nodeIndex >= 0 && nullptr != node);
    node->aabb_   = box.Fat(kDefaultBoxPadding);
    node->height_ = 0;
    node->handle_ = handle;
    InsertLeafNode(nodeIndex);
    assert(node->IsLeaf());
    return nodeIndex;
}

/**
 * @brief Removes the specified entry from the active collection.
 * @param index Zero-based element index.
 */
void Tree::Remove(int32_t index) {
    assert(index >= 0 && index < alloctor_.GetCapacity());
    TreeNode* node = GetNode(index);
    assert(nullptr != node);
    assert(node->IsLeaf());
    RemoveLeafNode(index);
    FreeNode(index);
}

/**
 * @brief Performs the update step for geometry.
 * @param index Zero-based element index.
 * @param box Axis-aligned bounds.
 */
void Tree::Update(int32_t index, const Box& box) {
    assert(index >= 0 && index < alloctor_.GetCapacity());
    TreeNode* node = GetNode(index);
    assert(nullptr != node);
    if (node->aabb_.Contains(box)) {
        return;
    }
    RemoveLeafNode(index);
    node->aabb_   = box.Fat(kDefaultBoxPadding);
    node->height_ = 0;
    assert(node->aabb_.Contains(box));
    InsertLeafNode(index);
    assert(node->IsLeaf());
}

/**
 * @brief Checks whether the tree contains no elements.
 * @return True when the active range is empty.
 */
bool Tree::Empty() const {
    return !!GetRootNode();
}

/**
 * @brief Calculates the size.
 * @return Computed size t.
 */
std::size_t Tree::CalcSize() const {
    std::size_t           size = 0;
    std::stack<TreeNode*> stack;
    stack.emplace(GetRootNode());
    while (!stack.empty()) {
        auto current = stack.top();
        stack.pop();
        if (nullptr == current) {
            continue;
        }

        if (!current->IsLeaf()) {
            stack.emplace(GetNode(current->children_[0]));
            stack.emplace(GetNode(current->children_[1]));
            continue;
        }
        ++size;
    }

    return size;
}

/**
 * @brief Obtains a node from the free list or grows the node storage.
 * @param node Node.
 * @return Alloc node.
 */
int32_t Tree::AllocNode(TreeNode** node) {
    TreeNode* newNode = nullptr;
    int32_t   index   = alloctor_.AllocNode(&newNode);
    assert(index >= 0 && nullptr != newNode);
    newNode->height_ = 0;

#if TS_AABB_TREE_HAS_FREE_MARKER
    newNode->free_ = false;
#endif

    if (nullptr != node) {
        *node = newNode;
    }

    return index;
}

/**
 * @brief Returns a node to the reusable free list.
 * @param index Zero-based element index.
 */
void Tree::FreeNode(int32_t index) {
    assert(index >= 0 && index < alloctor_.GetCapacity());
    TreeNode* node = GetNode(index);
    assert(nullptr != node);

#if TS_AABB_TREE_HAS_FREE_MARKER
    assert(!node->free_);
#endif

    node->parent_ = TreeNode::nil_tree_node_index_;
    node->height_ = -1;
    alloctor_.FreeNode(index);
}

/**
 * @brief Inserts the leaf node.
 * @param index Zero-based element index.
 */
void Tree::InsertLeafNode(int32_t index) {
    if (TreeNode::nil_tree_node_index_ == root_node_index_) {
        root_node_index_         = index;
        alloctor_[index].parent_ = TreeNode::nil_tree_node_index_;
        return;
    }

    /*
     * Find the best sibling node for the new node.
     */
    TreeNode* node = GetNode(index);
    assert(node);

#if TS_AABB_TREE_HAS_FREE_MARKER
    assert(!node->free_);
#endif

    Box newNodeAabb      = node->aabb_;
    int currentNodeIndex = root_node_index_;
    while (true) {
        TreeNode* currentNode = GetNode(currentNodeIndex);
        assert(currentNode);

#if TS_AABB_TREE_HAS_FREE_MARKER
        assert(!currentNode->free_);
#endif

        if (currentNode->IsLeaf()) {
            break;
        }

        /*
         * Merged aabb.
         */
        float volumeAabb = currentNode->aabb_.GetVolume();
        Box   mergedAabb;
        mergedAabb.MergeReplace(currentNode->aabb_, newNodeAabb);
        float mergedVolume = mergedAabb.GetVolume();

        /*
         * Compute the cost of making the current node the sibbling of the new node.
         */
        float costS = ((float)2.0) * mergedVolume;

        /*
         * Compute the minimum cost of pushing the new node further down the tree (inheritance
         * cost).
         */
        float costI = ((float)2.0) * (mergedVolume - volumeAabb);

        /*
         * Left.
         */
        int32_t   leftChild     = currentNode->children_[0];
        TreeNode* leftChildNode = GetNode(leftChild);
        assert(leftChildNode);

#if TS_AABB_TREE_HAS_FREE_MARKER
        assert(!leftChildNode->free_);
#endif

        /*
         * Compute the cost of descending into the left child.
         */
        float costLeft = 0;
        Box   currentAndLeftAabb;
        currentAndLeftAabb.MergeReplace(newNodeAabb, leftChildNode->aabb_);
        if (leftChildNode->IsLeaf()) {
            costLeft = currentAndLeftAabb.GetVolume() + costI;
        } else {
            float leftChildVolume = leftChildNode->aabb_.GetVolume();
            costLeft              = costI + currentAndLeftAabb.GetVolume() - leftChildVolume;
        }

        /*
         * Right.
         */
        int32_t   rightChild     = currentNode->children_[1];
        TreeNode* rightChildNode = GetNode(rightChild);
        assert(rightChildNode);

#if TS_AABB_TREE_HAS_FREE_MARKER
        assert(!rightChildNode->free_);
#endif

        /*
         * Compute the cost of descending into the right child.
         */
        float costRight = 0;
        Box   currentAndRightAabb;
        currentAndRightAabb.MergeReplace(newNodeAabb, rightChildNode->aabb_);
        if (rightChildNode->IsLeaf()) {
            costRight = currentAndRightAabb.GetVolume() + costI;
        } else {
            float rightChildVolume = rightChildNode->aabb_.GetVolume();
            costRight              = costI + currentAndRightAabb.GetVolume() - rightChildVolume;
        }

        /*
         * The cost of going down into the left or right child.
         */
        if (costS < costLeft && costS < costRight) {
            break;
        }

        /*
         * It is cheaper to go down into a child of the current node, choose the best child.
         */
        if (costLeft < costRight) {
            currentNodeIndex = leftChild;
        } else {
            currentNodeIndex = rightChild;
        }
    }

    int32_t   siblingNodeIndex = currentNodeIndex;
    TreeNode* siblingNode      = GetNode(siblingNodeIndex);
    assert(nullptr != siblingNode);

    /*
     * Create a new parent for the new node and the sibling node.
     */
    int32_t   oldParentNodeIndex = siblingNode->parent_;
    TreeNode* newParentNode      = nullptr;
    int32_t   newParentNodeIndex = AllocNode(&newParentNode);
    assert(newParentNodeIndex >= 0 && newParentNode);
    newParentNode->parent_ = oldParentNodeIndex;
    newParentNode->aabb_.MergeReplace(siblingNode->aabb_, newNodeAabb);
    newParentNode->height_ = siblingNode->height_ + 1;
    assert(newParentNode->height_ > 0);

    if (oldParentNodeIndex != TreeNode::nil_tree_node_index_) {
        TreeNode* oldParentNode = GetNode(oldParentNodeIndex);
        assert(nullptr != oldParentNode);
        assert(!oldParentNode->IsLeaf());
        if (oldParentNode->children_[0] == siblingNodeIndex) {
            oldParentNode->children_[0] = newParentNodeIndex;
        } else {
            oldParentNode->children_[1] = newParentNodeIndex;
        }
        newParentNode->children_[0] = siblingNodeIndex;
        newParentNode->children_[1] = index;
        siblingNode->parent_        = newParentNodeIndex;
        node->parent_               = newParentNodeIndex;
    } else {
        newParentNode->children_[0] = siblingNodeIndex;
        newParentNode->children_[1] = index;
        siblingNode->parent_        = newParentNodeIndex;
        node->parent_               = newParentNodeIndex;
        root_node_index_            = newParentNodeIndex;
    }

    /*
     * Move up in the tree to change the AABBs that have changed.
     */
    currentNodeIndex      = node->parent_;
    TreeNode* currentNode = GetNode(currentNodeIndex);
    assert(nullptr != currentNode && !currentNode->IsLeaf());
    while (currentNodeIndex != TreeNode::nil_tree_node_index_) {
        currentNodeIndex = BalanceSubTreeAtNode(currentNodeIndex);
        assert(alloctor_[index].IsLeaf());
        TreeNode* currentNode = GetNode(currentNodeIndex);
        assert(nullptr != currentNode);
        assert(!currentNode->IsLeaf());
        int32_t leftChildIndex = currentNode->children_[0];
        assert(TreeNode::nil_tree_node_index_ != leftChildIndex);
        TreeNode* leftChild = GetNode(leftChildIndex);
        assert(nullptr != leftChild);
        int32_t rightChildIndex = currentNode->children_[1];
        assert(TreeNode::nil_tree_node_index_ != rightChildIndex);
        TreeNode* rightChild = GetNode(rightChildIndex);
        assert(nullptr != rightChild);
        currentNode->height_ = std::max(leftChild->height_, rightChild->height_) + 1;
        assert(currentNode->height_ > 0);
        currentNode->aabb_.MergeReplace(leftChild->aabb_, rightChild->aabb_);
        currentNodeIndex = currentNode->parent_;
    }
    assert(alloctor_[index].IsLeaf());
}

/**
 * @brief Removes the leaf node.
 * @param index Zero-based element index.
 */
void Tree::RemoveLeafNode(int32_t index) {
    assert(index >= 0 && index < alloctor_.GetCapacity());
    TreeNode* node = GetNode(index);
    assert(nullptr != node && node->IsLeaf());

    if (root_node_index_ == index) {
        root_node_index_ = TreeNode::nil_tree_node_index_;
        return;
    }

    int32_t   parentNodeIndex = node->parent_;
    TreeNode* parentNode      = GetNode(parentNodeIndex);
    assert(nullptr != parentNode);
    int32_t siblingNodeIndex;
    if (parentNode->children_[0] == index) {
        siblingNodeIndex = parentNode->children_[1];
    } else {
        siblingNodeIndex = parentNode->children_[0];
    }
    TreeNode* siblingNode = GetNode(siblingNodeIndex);
    assert(nullptr != siblingNode);

    int32_t grandParentNodeIndex = parentNode->parent_;
    if (grandParentNodeIndex != TreeNode::nil_tree_node_index_) {
        TreeNode* grandParentNode = GetNode(grandParentNodeIndex);
        assert(nullptr != grandParentNode);
        if (grandParentNode->children_[0] == parentNodeIndex) {
            grandParentNode->children_[0] = siblingNodeIndex;
        } else {
            assert(grandParentNode->children_[1] == parentNodeIndex);
            grandParentNode->children_[1] = siblingNodeIndex;
        }
        siblingNode->parent_ = grandParentNodeIndex;
        FreeNode(parentNodeIndex);

        /*
         * Now, we need to recompute the AABBs of the node on the path back to the root and make
         * sure that the tree is still balanced.
         */
        int32_t currentNodeIndex = grandParentNodeIndex;
        while (TreeNode::nil_tree_node_index_ != currentNodeIndex) {
            currentNodeIndex      = BalanceSubTreeAtNode(currentNodeIndex);
            TreeNode* currentNode = GetNode(currentNodeIndex);
            assert(nullptr != currentNode);
            assert(!currentNode->IsLeaf());

            int32_t childLeftIndex = currentNode->children_[0];
            assert(TreeNode::nil_tree_node_index_ != childLeftIndex);
            TreeNode* childLeft = GetNode(childLeftIndex);
            assert(nullptr != childLeft);
            int32_t childRightIndex = currentNode->children_[1];
            assert(TreeNode::nil_tree_node_index_ != childRightIndex);
            TreeNode* childRight = GetNode(childRightIndex);
            assert(nullptr != childRight);

            /*
             * Recompute the AABB and the height of the current node.
             */
            currentNode->aabb_.MergeReplace(childLeft->aabb_, childRight->aabb_);
            currentNode->height_ = std::max(childLeft->height_, childRight->height_) + 1;
            assert(currentNode->height_ > 0);

            currentNodeIndex = currentNode->parent_;
        }
    } else {
        root_node_index_     = siblingNodeIndex;
        siblingNode->parent_ = TreeNode::nil_tree_node_index_;
        FreeNode(parentNodeIndex);
    }
}

/**
 * @brief Performs the tree rotation selected for the supplied subtree.
 * @param index Zero-based element index.
 * @return Balance sub tree at node.
 */
int32_t Tree::BalanceSubTreeAtNode(int32_t index) {
    assert(index >= 0 && index < alloctor_.GetCapacity());
    TreeNode* node = GetNode(index);
    assert(nullptr != node);

    if (node->IsLeaf() || node->height_ < 2) {
        return index;
    }

    int32_t nodeBid = node->children_[0];
    assert(nodeBid >= 0 && nodeBid < alloctor_.GetCapacity());
    TreeNode* nodeB = GetNode(nodeBid);
    assert(nullptr != nodeB);
    int32_t nodeCid = node->children_[1];
    assert(nodeCid >= 0 && nodeCid < alloctor_.GetCapacity());
    TreeNode* nodeC = GetNode(nodeCid);
    assert(nullptr != nodeC);

    /*
     * Compute the factor of the left and right sub-trees.
     */
    int32_t balanceFactor = nodeC->height_ - nodeB->height_;

    if (balanceFactor > 1) {
        assert(!nodeC->IsLeaf());

        int32_t nodeFid = nodeC->children_[0];
        assert(nodeFid >= 0 && nodeFid < alloctor_.GetCapacity());
        TreeNode* nodeF   = GetNode(nodeFid);
        int32_t   nodeGid = nodeC->children_[1];
        assert(nodeGid >= 0 && nodeGid < alloctor_.GetCapacity());
        TreeNode* nodeG = GetNode(nodeGid);

        nodeC->children_[0] = index;
        nodeC->parent_      = node->parent_;
        node->parent_       = nodeCid;

        if (TreeNode::nil_tree_node_index_ != nodeC->parent_) {
            TreeNode* parent = GetNode(nodeC->parent_);
            assert(nullptr != parent);
            if (parent->children_[0] == index) {
                parent->children_[0] = nodeCid;
            } else {
                assert(parent->children_[1] == index);
                parent->children_[1] = nodeCid;
            }
        } else {
            root_node_index_ = nodeCid;
        }
        assert(!nodeC->IsLeaf() && !node->IsLeaf());

        if (nodeF->height_ > nodeG->height_) {
            nodeC->children_[1] = nodeFid;
            node->children_[1]  = nodeGid;
            nodeG->parent_      = index;

            /*
             * Recompute the AABB of node A and C.
             */
            node->aabb_.MergeReplace(nodeB->aabb_, nodeG->aabb_);
            nodeC->aabb_.MergeReplace(node->aabb_, nodeF->aabb_);

            /*
             * Recompute the height of node A and C.
             */
            node->height_  = std::max(nodeB->height_, nodeG->height_) + 1;
            nodeC->height_ = std::max(node->height_, nodeF->height_) + 1;
            assert(node->height_ > 0 && nodeC->height_ > 0);
        } else {
            nodeC->children_[1] = nodeGid;
            node->children_[1]  = nodeFid;
            nodeF->parent_      = index;

            /*
             * Recompute the AABB of node A and C.
             */
            node->aabb_.MergeReplace(nodeB->aabb_, nodeF->aabb_);
            nodeC->aabb_.MergeReplace(node->aabb_, nodeG->aabb_);

            /*
             * Recompute the height of node A and C.
             */
            node->height_  = std::max(nodeB->height_, nodeF->height_) + 1;
            nodeC->height_ = std::max(node->height_, nodeG->height_) + 1;
            assert(node->height_ > 0 && nodeC->height_ > 0);
        }

        return nodeCid;
    }

    if (balanceFactor < -1) {
        assert(!nodeB->IsLeaf());

        int32_t nodeFid = nodeB->children_[0];
        assert(nodeFid >= 0 && nodeFid < alloctor_.GetCapacity());
        TreeNode* nodeF   = GetNode(nodeFid);
        int32_t   nodeGid = nodeB->children_[1];
        assert(nodeGid >= 0 && nodeGid < alloctor_.GetCapacity());
        TreeNode* nodeG = GetNode(nodeGid);

        nodeB->children_[0] = index;
        nodeB->parent_      = node->parent_;
        node->parent_       = nodeBid;

        if (TreeNode::nil_tree_node_index_ != nodeB->parent_) {
            TreeNode* parent = GetNode(nodeB->parent_);
            assert(nullptr != parent);

            if (parent->children_[0] == index) {
                parent->children_[0] = nodeBid;
            } else {
                assert(parent->children_[1] == index);
                parent->children_[1] = nodeBid;
            }
        } else {
            root_node_index_ = nodeBid;
        }
        assert(!nodeB->IsLeaf() && !node->IsLeaf());

        if (nodeF->height_ > nodeG->height_) {
            nodeB->children_[1] = nodeFid;
            node->children_[0]  = nodeGid;
            nodeG->parent_      = index;

            /*
             * Recompute the AABB of node A and B.
             */
            node->aabb_.MergeReplace(nodeC->aabb_, nodeG->aabb_);
            nodeB->aabb_.MergeReplace(node->aabb_, nodeF->aabb_);

            /*
             * Recompute the height of node A and B.
             */
            node->height_  = std::max(nodeC->height_, nodeG->height_) + 1;
            nodeB->height_ = std::max(node->height_, nodeF->height_) + 1;
            assert(node->height_ > 0 && nodeB->height_ > 0);
        } else {
            nodeB->children_[1] = nodeGid;
            node->children_[0]  = nodeFid;
            nodeF->parent_      = index;

            /*
             * Recompute the AABB of node A and B.
             */
            node->aabb_.MergeReplace(nodeC->aabb_, nodeF->aabb_);
            nodeB->aabb_.MergeReplace(node->aabb_, nodeG->aabb_);

            /*
             * Recompute the height of node A and B.
             */
            node->height_  = std::max(nodeC->height_, nodeF->height_) + 1;
            nodeB->height_ = std::max(node->height_, nodeG->height_) + 1;
            assert(node->height_ > 0 && nodeB->height_ > 0);
        }

        return nodeBid;
    }

    return index;
}

}
