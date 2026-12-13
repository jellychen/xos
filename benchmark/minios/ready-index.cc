/**
 * @file ready-index.cc
 * @brief Check the kernel ready index against stable upper-bound insertion.
 */

#include "process/ready-index.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <random>
#include <vector>

namespace {

struct Node {
    /**
     * @brief Predecessor in scheduling order.
     */
    Node* ready_previous_;

    /**
     * @brief Successor in scheduling order.
     */
    Node* ready_next_;

    /**
     * @brief Parent in the balanced ready tree.
     */
    Node* ready_parent_;

    /**
     * @brief Left and right subtrees ordered by virtual runtime.
     */
    Node* ready_child_[2];

    /**
     * @brief Cached height for balance checks.
     */
    unsigned ready_height_;

    /**
     * @brief Scheduler key used to order the simulated tasks.
     */
    uint64_t virtual_runtime_;
};

using Index = XOS::MiniOS::Detail::ReadyIndex<Node>;

/**
 * @brief Check both directions, subtree height, balance and in-order identity.
 */
unsigned Verify(Node* node, Node* parent, Node*& cursor) {
    if (!node) {
        return 0;
    }
    assert(node->ready_parent_ == parent);
    const unsigned left = Verify(node->ready_child_[0], node, cursor);
    assert(node == cursor);
    cursor               = cursor->ready_next_;
    const unsigned right = Verify(node->ready_child_[1], node, cursor);
    assert(left <= right + 1 && right <= left + 1);
    assert(node->ready_height_ == 1 + std::max(left, right));
    return node->ready_height_;
}

/**
 * @brief Compare lookup times on the same list, with the index active or absent.
 */
uintptr_t Measure(const Index& index, Node* first, Node* last, const char* label) {
    const auto         start    = std::chrono::steady_clock::now();
    uintptr_t          checksum = 0;
    constexpr unsigned queries  = 32768;
    for (unsigned i = 0; i < queries; ++i) {
        Node* hit = index.Predecessor(first, last, (i * 7919u) % 1024);
        checksum += reinterpret_cast<uintptr_t>(hit);
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    std::printf(
        "Ready index %s %.1f ns/lookup\n",
        label,
        std::chrono::duration<double, std::nano>(elapsed).count() / queries);
    return checksum;
}

}  // namespace

int main() {
    Index              index{};
    std::mt19937       random(3271);
    std::vector<Node*> order;
    std::vector<Node>  nodes(4096);
    Node*              first = nullptr;
    Node*              last  = nullptr;
    for (unsigned round = 0; round < 4; ++round) {
        for (Node& node : nodes) {
            const auto i          = order.size();
            node.virtual_runtime_ = round == 0   ? i
                                    : round == 1 ? nodes.size() - i
                                    : round == 2 ? 17
                                                 : random() % 1024;
            const auto position =
                std::upper_bound(order.begin(), order.end(), &node, [](Node* a, Node* b) {
                    return a->virtual_runtime_ < b->virtual_runtime_;
                });
            Node* prev = index.Predecessor(first, last, node.virtual_runtime_);
            assert(prev == (position == order.begin() ? nullptr : position[-1]));
            Node* next                            = prev ? prev->ready_next_ : first;
            node.ready_previous_                  = prev;
            node.ready_next_                      = next;
            (prev ? prev->ready_next_ : first)    = &node;
            (next ? next->ready_previous_ : last) = &node;
            order.insert(position, &node);
            index.Link(node, first);
        }
        if (round == 3) {
            const auto scan = Measure(Index{}, first, last, "scan");
            assert(Measure(index, first, last, "AVL") == scan);
        }
        while (!order.empty()) {
            if (order.size() > 8) {
                Node* root = first;
                while (root->ready_parent_) {
                    root = root->ready_parent_;
                }
                Node* cursor = first;
                Verify(root, nullptr, cursor);
                assert(!cursor);
            }
            const auto i    = random() % order.size();
            Node&      node = *order[i];
            Node*      prev = node.ready_previous_;
            Node*      next = node.ready_next_;
            assert(prev == (i ? order[i - 1] : nullptr));
            assert(next == (i + 1 == order.size() ? nullptr : order[i + 1]));
            node.virtual_runtime_ += 4096;
            (prev ? prev->ready_next_ : first)    = next;
            (next ? next->ready_previous_ : last) = prev;
            index.Unlink(node, first);
            order.erase(order.begin() + i);
        }
        assert(!first && !last);
    }
    std::puts("Ready index: 4096 threads, FIFO ties, charged removals and reuse: PASS");
}
