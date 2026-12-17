/**
 * @file thread-fence.cc
 * @brief Provides explicit release and acquire fences for shared state.
 */

#include "thread-fence.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Publishes the supplied value.
 */
void ThreadFence::Store() {
    std::atomic_thread_fence(std::memory_order_release);
}

/**
 * @brief Reads the current value.
 */
void ThreadFence::Load() {
    std::atomic_thread_fence(std::memory_order_acquire);
}

}
