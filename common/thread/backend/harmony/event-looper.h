/**
 * @file event-looper.h
 * @brief Binds an OpenHarmony Node-API environment to a Common host event loop.
 */

#ifndef COMMON_THREAD_BACKEND_HARMONY_EVENT_LOOPER_H
#define COMMON_THREAD_BACKEND_HARMONY_EVENT_LOOPER_H

#include "../../event-looper.h"

#include <napi/native_api.h>

namespace XOS::Common {

/**
 * @brief Attach tasks and timers to an existing OpenHarmony ArkTS host thread.
 * @param env Live Node-API environment borrowed from a callback on the target thread.
 * @param taskCapacity Positive limit for pending tasks and timers.
 * @return Owned host looper, invalid_argument for invalid input, device_or_resource_busy
 *         for a second looper on the thread, or a native setup error.
 * @details Call CreateHarmonyEventLooper(env) inside the native callback that binds
 *          the application. Use EventLooper::CurrentTaskRunner() and Timer::Current()
 *          on that thread. The host drives dispatch. Destroy the looper on the owner,
 *          outside of its callbacks. Environment cleanup stops further dispatch.
 * @throws std::bad_alloc If allocation fails.
 */
[[nodiscard]] EventLooper::CreateResult CreateHarmonyEventLooper(
    napi_env    env,
    std::size_t taskCapacity = 128);

}  // namespace XOS::Common

#endif  // COMMON_THREAD_BACKEND_HARMONY_EVENT_LOOPER_H
