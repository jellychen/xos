/**
 * @file node.h
 * @brief Shared graph fixture for heap tests and throughput measurement.
 */

#ifndef BENCHMARK_MEMORA_NODE_H
#define BENCHMARK_MEMORA_NODE_H

#include "components/memora/memora.h"

#include <cstdint>

namespace Fixture {

/**
 * @brief An immutable value with two independently replaceable links.
 */
struct Node final {
    /**
     * @brief Payload assigned before publication and atomic child links.
     */
    std::uint64_t               value_;
    XOS::Memora::Field<Node, 2> links_;

    /**
     * @brief Initializes a node before sharing it.
     * @param value Identifier for validation.
     */
    explicit Node(std::uint64_t value) noexcept : value_(value) {
    }

    /**
     * @brief Exposes the only reference array to the collector.
     */
    MEMORA_FIELDS(&Node::links_)
};

}

#endif
