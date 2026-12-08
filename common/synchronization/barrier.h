/**
 * @file barrier.h
 * @brief Provides the upstream Abseil barrier API.
 */

#ifndef COMMON_SYNCHRONIZATION_BARRIER_H
#define COMMON_SYNCHRONIZATION_BARRIER_H

#include <absl/synchronization/barrier.h>

namespace XOS::Common {

/**
 * @brief Rendezvous for a fixed number of threads.
 */
using absl::Barrier;

}  // namespace XOS::Common

#endif  // COMMON_SYNCHRONIZATION_BARRIER_H
