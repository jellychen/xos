/**
 * @file dispatch.h
 * @brief Declares dispatch for the module's asynchronous requests.
 */

#ifndef XOS_LOCATION_DISPATCH_H
#define XOS_LOCATION_DISPATCH_H

#include <functional>

namespace XOS::Location::Detail {

/**
 * @brief Enqueue a task without blocking the native caller.
 * @param task Callable moved to the worker or event loop. It must handle its own exceptions.
 * @return True after submission, or false when the scheduler could not accept the task.
 */
bool Dispatch(std::function<void()> task) noexcept;

}  // namespace XOS::Location::Detail

#endif  // XOS_LOCATION_DISPATCH_H
