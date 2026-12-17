/**
 * @file tree-node.cc
 * @brief Tree node for geometry primitives.
 */

#include "tree-node.h"

namespace XOS::TS::Math3D::AABB {

/**
 * @brief Tests whether the tree node is leaf.
 * @return True when the tree node is leaf.
 */
bool TreeNode::IsLeaf() const {
    return 0 == height_;
}

}
