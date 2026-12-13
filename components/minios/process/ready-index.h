/**
 * @file ready-index.h
 * @brief Intrusive AVL index for long ordinary ready lists.
 */

#ifndef MINIOS_PROCESS_READY_INDEX_H
#define MINIOS_PROCESS_READY_INDEX_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Indexes the exact list order, including FIFO ties, without allocating memory.
 * @details The scheduler owns all mutations. Small lists use the two-ended scan.
 * Once enabled, the index stays active until the queue shrinks to eight threads.
 */
template <typename Node>
class ReadyIndex {
public:

    /**
     * @brief Finds the last node with a key no greater than runtime.
     */
    [[nodiscard]] Node* Predecessor(Node* first, Node* last, uint64_t runtime) const noexcept {
        if (!last || runtime >= last->virtual_runtime_) {
            return last;
        }
        if (runtime < first->virtual_runtime_) {
            return nullptr;
        }
        if (root_) {
            Node* previous = nullptr;
            for (Node* node = root_; node;) {
                const bool right = node->virtual_runtime_ <= runtime;
                if (right) {
                    previous = node;
                }
                node = node->ready_child_[right];
            }
            return previous;
        }
        if (runtime - first->virtual_runtime_ < last->virtual_runtime_ - runtime) {
            while (first->ready_next_->virtual_runtime_ <= runtime) {
                first = first->ready_next_;
            }
            return first;
        }
        do {
            last = last->ready_previous_;
        } while (last->virtual_runtime_ > runtime);
        return last;
    }

    /**
     * @brief Records a node after both list links are installed.
     */
    void Link(Node& node, Node* first) noexcept {
        ++count_;
        if (root_) {
            Attach(node, node.ready_previous_, node.ready_next_);
        } else if (count_ > 32) {
            for (Node* item = first; item; item = item->ready_next_) {
                Attach(*item, item->ready_previous_, nullptr);
            }
        }
    }

    /**
     * @brief Erases by identity even if the scheduler already charged the runtime.
     */
    void Unlink(Node& node, Node* first) noexcept {
        --count_;
        if (!root_) {
            return;
        }
        if (count_ <= 8) {
            root_ = nullptr;
            for (Node* item = first; item; item = item->ready_next_) {
                Clear(*item);
            }
            Clear(node);
            return;
        }
        Node* parent = node.ready_parent_;
        Node* left   = node.ready_child_[0];
        Node* right  = node.ready_child_[1];
        if (!left || !right) {
            Replace(node, left ? left : right);
        } else {
            /*
             * List order gives the successor without another tree descent.
             */
            Node* successor = node.ready_next_;
            parent          = successor->ready_parent_;
            if (parent != &node) {
                Replace(*successor, successor->ready_child_[1]);
                Connect(*successor, true, right);
            } else {
                parent = successor;
            }
            Replace(node, successor);
            Connect(*successor, false, left);
        }
        Clear(node);
        Repair(parent);
    }

private:

    /**
     * @brief Root of the balanced scheduling tree, null when empty.
     */
    Node* root_ = nullptr;

    /**
     * @brief Number of nodes currently indexed.
     */
    unsigned count_ = 0;

    static void Clear(Node& node) noexcept {
        node.ready_parent_   = nullptr;
        node.ready_child_[0] = node.ready_child_[1] = nullptr;
        node.ready_height_                          = 1;
    }

    static int Height(Node* node) noexcept {
        return node ? node->ready_height_ : 0;
    }

    static int Balance(Node& node) noexcept {
        return Height(node.ready_child_[1]) - Height(node.ready_child_[0]);
    }

    static void Update(Node& node) noexcept {
        const int left     = Height(node.ready_child_[0]);
        const int right    = Height(node.ready_child_[1]);
        node.ready_height_ = 1 + (left > right ? left : right);
    }

    static void Connect(Node& parent, bool right, Node* child) noexcept {
        parent.ready_child_[right] = child;
        if (child) {
            child->ready_parent_ = &parent;
        }
    }

    void Replace(Node& node, Node* replacement) noexcept {
        if (Node* parent = node.ready_parent_) {
            Connect(*parent, parent->ready_child_[1] == &node, replacement);
        } else {
            root_ = replacement;
            if (root_) {
                root_->ready_parent_ = nullptr;
            }
        }
    }

    Node* Rotate(Node& node, bool rightChild) noexcept {
        Node* pivot = node.ready_child_[rightChild];
        Replace(node, pivot);
        Connect(node, rightChild, pivot->ready_child_[!rightChild]);
        Connect(*pivot, !rightChild, &node);
        Update(node);
        Update(*pivot);
        return pivot;
    }

    void Repair(Node* node) noexcept {
        while (node) {
            const int balance = Balance(*node);
            if (balance < -1 || balance > 1) {
                const bool right = balance > 0;
                Node&      child = *node->ready_child_[right];
                if ((right ? 1 : -1) * Balance(child) < 0) {
                    Rotate(child, !right);
                }
                node = Rotate(*node, right);
            } else {
                Update(*node);
            }
            node = node->ready_parent_;
        }
    }

    /**
     * @brief Adjacent in-order neighbors always have a free link between them.
     */
    void Attach(Node& node, Node* previous, Node* next) noexcept {
        Clear(node);
        if (!root_) {
            root_ = &node;
        } else if (previous && !previous->ready_child_[1]) {
            Connect(*previous, true, &node);
        } else {
            Connect(*next, false, &node);
        }
        Repair(node.ready_parent_);
    }
};

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_PROCESS_READY_INDEX_H
