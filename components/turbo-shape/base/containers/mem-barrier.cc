/**
 * @file mem-barrier.cc
 * @brief Mem barrier for geometry primitives.
 */

#include "mem-barrier.h"

namespace XOS::TS::Base {

static std::atomic<int> sharedData;

/**
 * @brief Reads the current value.
 */
void MemBarrier::Load() {
    sharedData.load(std::memory_order_seq_cst);
}

/**
 * @brief Publishes the supplied value.
 */
void MemBarrier::Store() {
    sharedData.store(0, std::memory_order_seq_cst);
}

}
