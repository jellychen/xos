/**
 * @file native-listener.h
 * @brief Defines the native listener interface.
 */

#ifndef XOS_IPC_BACKEND_NATIVE_LISTENER_H
#define XOS_IPC_BACKEND_NATIVE_LISTENER_H

#include "native-channel.h"

namespace XOS::Ipc::Detail {

/**
 * @brief Owns an endpoint and accepts native byte streams.
 */
class NativeListener {
public:

    /**
     * @brief Releases platform listener resources.
     */
    virtual ~NativeListener() = default;

    /**
     * @brief Accepts a connection.
     * @param deadline Absolute deadline for the attempt.
     * @return Owned connection or an error.
     */
    [[nodiscard]] virtual Result<std::unique_ptr<NativeChannel>> Accept(
        Common::Deadline deadline) = 0;
};

/**
 * @brief Publishes a native endpoint.
 * @param endpoint Local address to claim.
 * @return Owned listener or an error.
 */
[[nodiscard]] Result<std::unique_ptr<NativeListener>> BindNative(const Endpoint& endpoint);

}  // namespace XOS::Ipc::Detail

#endif  // XOS_IPC_BACKEND_NATIVE_LISTENER_H
