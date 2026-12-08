/**
 * @file host.h
 * @brief Lets a platform application provide clipboard operations in its native UI context.
 */

#ifndef XOS_CLIPBOARD_HOST_H
#define XOS_CLIPBOARD_HOST_H

#include "clipboard.h"

#include <functional>
#include <memory>

namespace XOS::Clipboard {

/**
 * @brief Optional provider for an application that owns the platform clipboard context.
 * @details Only one clipboard operation runs at a time. Synchronous calls use the calling thread.
 *          Asynchronous calls can use the host dispatcher. A synchronous call during an active
 *          operation returns device_or_resource_busy. Keep native services captured by callbacks
 *          alive until queued and active transfers finish.
 */
struct Host {
    /**
     * @brief Read the current clipboard. An empty name requests available representations.
     */
    std::function<ReadResult(std::string_view)> read_;

    /**
     * @brief Publish owned native data prepared from the borrowed item.
     */
    std::function<std::error_code(const Data&)> write_;

    /**
     * @brief Schedule an asynchronous operation on the host's clipboard thread.
     * @details Must be thread-safe and must not throw after accepting work. On success it runs the
     * task once, or releases it without running it if the event loop shuts down. On failure return
     * an error without running the task. Running or releasing it may invoke completion, so do so
     * outside locks needed by callbacks. Leave empty when the host operations can run on whichever
     * thread advances the clipboard queue.
     */
    std::function<std::error_code(std::function<void()>)> dispatch_;
};

/**
 * @brief Install a process-wide clipboard host or restore the native backend.
 * @param host Shared provider with both callbacks, or null to restore the default.
 * @details The host's callbacks are copied when installed. Queued and active operations retain
 *          the provider selected when they were submitted.
 * @return Success, invalid_argument for a missing callback, or an error copying the provider.
 */
[[nodiscard]] std::error_code SetHost(std::shared_ptr<const Host> host) noexcept;

}  // namespace XOS::Clipboard

#endif  // XOS_CLIPBOARD_HOST_H
