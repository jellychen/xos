/**
 * @file opt-traversal.h
 * @brief Walks intrusive AST trees without a recursion stack or heap scratch.
 */

#ifndef GLSL_OPT_TRAVERSAL_H
#define GLSL_OPT_TRAVERSAL_H

#include "../ast/ir-node.h"

namespace GLSL {

/**
 * @brief Advances a pre-order walk within one direct subtree.
 * @tparam Node Mutable or const node type shared by the walk.
 * @param root Boundary whose siblings are excluded from the traversal.
 * @param current Previously visited node.
 * @param descend Whether to visit the current node's own children.
 * @return Next direct node, or null at the end.
 */
template <typename Node>
Node* OptNextNode(Node& root, Node& current, bool descend = true) noexcept {
    if (descend && current.GetChild() != nullptr) {
        return current.GetChild();
    }

    auto* node = &current;
    while (node != &root) {
        if (node->GetSibling() != nullptr) {
            return node->GetSibling();
        }
        node = node->GetParent();
    }

    return nullptr;
}

/**
 * @brief Visits children before parents, retaining the return point across local rewrites.
 * @tparam Visit Callable that can replace its argument and returns the resulting node.
 * @param root Boundary of the direct tree.
 * @param visit Rewriter limited to the visited node and its own subtree.
 * @return Result of visiting the root.
 */
template <typename Visit>
IrNode* OptPostOrder(IrNode& root, Visit&& visit) {
    auto* node = &root;
    while (true) {
        while (node->GetChild() != nullptr) {
            node = node->GetChild();
        }

        while (node != &root && node->GetSibling() == nullptr) {
            auto* parent = node->GetParent();
            visit(*node);
            node = parent;
        }
        if (node == &root) {
            return visit(root);
        }

        auto* sibling = node->GetSibling();
        visit(*node);
        node = sibling;
    }
}

}

#endif
