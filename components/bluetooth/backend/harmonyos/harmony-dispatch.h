/**
 * @file harmony-dispatch.h
 * @brief Declares the thread-safe boundary between native Bluetooth and ArkTS.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_HARMONYOS_HARMONY_DISPATCH_H
#define XOS_IO_BLUETOOTH_BACKEND_HARMONYOS_HARMONY_DISPATCH_H

#include "../notification-queue.h"
#include "harmony-request.h"

namespace XOS::Bluetooth::Detail {

/**
 * @brief Registers a connection sink with the live application host.
 * @param notifications Queue to receive this client's updates.
 * @return A nonzero session token or HOST_NOT_READY.
 */
[[nodiscard]] Result<std::uint32_t> OpenHarmonySession(
    const std::shared_ptr<NotificationQueue>& notifications);

/**
 * @brief Removes the session and queues best-effort native resource cleanup.
 * @param session Token returned by OpenHarmonySession.
 */
void CloseHarmonySession(std::uint32_t session) noexcept;

/**
 * @brief Runs a native request on the host event loop and waits for its reply.
 * @param request Owned command to deliver to ArkTS.
 * @param timeout Maximum wait in milliseconds.
 * @return Host payload or a portable error.
 */
[[nodiscard]] Result<Bytes> DispatchHarmony(
    HarmonyRequest&&          request,
    std::chrono::milliseconds timeout);

}  // namespace XOS::Bluetooth::Detail

#endif  // XOS_IO_BLUETOOTH_BACKEND_HARMONYOS_HARMONY_DISPATCH_H
