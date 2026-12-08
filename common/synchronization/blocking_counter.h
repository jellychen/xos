/**
 * @file blocking_counter.h
 * @brief Provides the upstream Abseil blocking counter API.
 */

#ifndef COMMON_SYNCHRONIZATION_BLOCKING_COUNTER_H
#define COMMON_SYNCHRONIZATION_BLOCKING_COUNTER_H

#include <absl/synchronization/blocking_counter.h>

namespace XOS::Common {

/**
 * @brief Waits for a fixed number of operations to complete.
 */
using absl::BlockingCounter;

}  // namespace XOS::Common

#endif  // COMMON_SYNCHRONIZATION_BLOCKING_COUNTER_H
