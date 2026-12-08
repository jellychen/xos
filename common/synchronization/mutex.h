/**
 * @file mutex.h
 * @brief Provides the upstream Abseil mutex API.
 */

#ifndef COMMON_SYNCHRONIZATION_MUTEX_H
#define COMMON_SYNCHRONIZATION_MUTEX_H

#include <absl/synchronization/mutex.h>

namespace XOS::Common {

/**
 * @brief Protects shared state with exclusive or shared locking.
 */
using absl::Mutex;

/**
 * @brief Waits for notification while temporarily releasing its associated mutex.
 */
using absl::CondVar;

/**
 * @brief Borrows a predicate evaluated under its mutex.
 */
using absl::Condition;

/**
 * @brief Holds a mutex exclusively for the lifetime of the guard.
 */
using absl::MutexLock;

/**
 * @brief Holds a shared lock for the lifetime of the guard.
 */
using absl::ReaderMutexLock;

/**
 * @brief Holds an exclusive writer lock for the lifetime of the guard.
 */
using absl::WriterMutexLock;

}  // namespace XOS::Common

#endif  // COMMON_SYNCHRONIZATION_MUTEX_H
