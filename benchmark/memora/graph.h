/**
 * @file graph.h
 * @brief Fixed-length cyclic graphs shared by CPU and tracing benchmarks.
 */

#ifndef BENCHMARK_MEMORA_GRAPH_H
#define BENCHMARK_MEMORA_GRAPH_H

#include "node.h"

#include <cstddef>
#include <cstdlib>
#include <utility>

namespace Fixture {

/**
 * @brief Builds equal-length chains with a back edge to each owning root.
 * @param gc Active allocator.
 * @param roots Root array sized by the caller.
 * @param depth Number of nodes per chain including the root.
 */
inline void
BuildGraph(XOS::Memora::Thread& gc, XOS::Memora::Batch<Node>& roots, std::size_t depth) {
    for (std::size_t i = 0; i < roots.Capacity(); ++i) {
        if (!roots.Emplace(i)) {
            std::abort();
        }
    }
    for (std::size_t i = 0; i < roots.Size(); ++i) {
        /*
         * Allocate the transitive portion separately from the contiguous roots.
         */
        auto root = roots.Get(i);
        auto tail = root.Clone();
        for (std::size_t j = 1; j < depth; ++j) {
            /*
             * Each node is reached through its parent and links back to its root.
             */
            auto child = gc.Make<Node>(i + j);
            child.Set(root, 1);
            tail.Set(child);
            tail = std::move(child);
        }
    }
}

/**
 * @brief Confirms reachability and both edge directions after the timed region.
 * @param roots Surviving roots.
 * @param depth Expected node count per chain.
 */
inline void VerifyGraph(const XOS::Memora::Batch<Node>& roots, std::size_t depth) {
    for (std::size_t i = 0; i < roots.Size(); ++i) {
        /*
         * Follow precisely one chain and validate each back edge.
         */
        auto node = roots.Get(i);
        if (!node || node->value_ != i) {
            std::abort();
        }
        for (std::size_t j = 1; j < depth; ++j) {
            node = node.Get();
            if (!node || node->value_ != i + j) {
                std::abort();
            }

            /*
             * Every descendant retains its chain's root.
             */
            auto root = node.Get(1);
            if (!root || root->value_ != i) {
                std::abort();
            }
        }
        if (node.Get()) {
            std::abort();
        }
    }
}

}

#endif
