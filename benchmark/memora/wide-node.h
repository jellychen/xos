/**
 * @file wide-node.h
 * @brief Wide graph fixture for parallel marking and stack overflow tests.
 */

#ifndef BENCHMARK_MEMORA_WIDE_NODE_H
#define BENCHMARK_MEMORA_WIDE_NODE_H

#include "components/memora/memora.h"

namespace Fixture {

/**
 * @brief A wide root with independent child slots and precise edges.
 */
struct WideNode final {
    /**
     * @brief Each scan can discover more descendants than a private stack can hold.
     */
    XOS::Memora::Field<WideNode, 520> edges_;

    /**
     * @brief Registers every slot, including currently empty ones.
     */
    MEMORA_FIELDS(&WideNode::edges_)
};
}

#endif
