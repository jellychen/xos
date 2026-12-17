/**
 * @file spinlocker.cc
 * @brief Provides exclusive access for short critical sections.
 */

#include "spinlocker.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Acquires exclusive access to the protected resource.
 */
void Spinlocker::Lock() {
    /*
     * Spin until the lock is available.
     */
    while (locked_.test_and_set(std::memory_order_acquire)) {
    }
}

/**
 * @brief Releases exclusive access to the protected resource.
 */
void Spinlocker::Unlock() {
    locked_.clear(std::memory_order_release);
}

}
