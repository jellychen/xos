/**
 * @file android-dispatch.h
 * @brief Schedules clipboard operations on the Android application's main looper.
 */

#ifndef XOS_CLIPBOARD_ANDROID_DISPATCH_H
#define XOS_CLIPBOARD_ANDROID_DISPATCH_H

#include <functional>
#include <system_error>

namespace XOS::Clipboard::Detail {

/**
 * @brief Bind the native dispatch channel while installing the clipboard service on the UI thread.
 */
void PrepareAndroidDispatch();

/**
 * @brief Execute on the main looper, posting without waiting from a worker.
 * @param task Clipboard operation to execute once.
 * @return Success or an error before executing the task.
 */
[[nodiscard]] std::error_code DispatchAndroid(std::function<void()> task);

}  // namespace XOS::Clipboard::Detail

#endif  // XOS_CLIPBOARD_ANDROID_DISPATCH_H
