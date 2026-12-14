/**
 * @file backend.h
 * @brief Native scheduling boundary.
 */

#ifndef XOS_RAF_PLATFORM_BACKEND_H
#define XOS_RAF_PLATFORM_BACKEND_H

#include "../screens.h"

#include <functional>

namespace XOS::Animation::Detail {

/**
 * @brief One outstanding native notification.
 */
using RequestId = std::uintptr_t;

/**
 * @brief Attach optional native cancellation to the last outstanding request.
 * @param ticket Identifier of the batch being armed.
 * @param cancel Owned action executed only on explicit cancellation, on the UI thread.
 */
void SetCancellation(RequestId ticket, std::function<void()> cancel);

/**
 * @brief Arm one native frame notification on the calling UI thread.
 * @param ticket Unique batch identifier to pass to Deliver asynchronously.
 * @param window Borrowed native window or null for the primary display clock.
 * @return OK when armed or a platform error.
 */
[[nodiscard]] DisplayStatus Schedule(RequestId ticket, void* window);

/**
 * @brief Run a frozen batch in registration order on the requesting thread.
 * @param ticket Batch identifier supplied to Schedule.
 * @param milliseconds Native monotonic frame time in milliseconds.
 */
void Deliver(RequestId ticket, double milliseconds);

/**
 * @brief Release an interrupted native batch without invoking its callbacks.
 * @param ticket Original source identifier. Completed tickets are ignored.
 */
void Fail(RequestId ticket) noexcept;

}

#endif
