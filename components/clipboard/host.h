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
 *          Asynchronous calls can use the host dispatcher. Reentering a pending operation returns
 *          device_or_resource_busy. Keep callbacks immutable
 *          after installation and keep their native services alive until active transfers finish.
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
     * @details Must be thread-safe and must not throw after accepting work. On success it owns the
     * task and runs it exactly once. On failure it returns an error without running the task. Leave
     * empty when the host operations may run immediately on the calling thread.
     */
    std::function<std::error_code(std::function<void()>)> dispatch_;
};

/**
 * @brief Install a process-wide clipboard host or restore the native backend.
 * @param host Shared provider with both callbacks, or null to restore the default.
 * @details Thread-safe replacement takes effect for the next operation. An active operation
 *          retains its original provider until completion.
 * @return Success or invalid_argument if either callback is missing.
 */
[[nodiscard]] std::error_code SetHost(std::shared_ptr<const Host> host) noexcept;

}  // namespace XOS::Clipboard

#endif  // XOS_CLIPBOARD_HOST_H
