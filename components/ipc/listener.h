/**
 * @file listener.h
 * @brief Binds a named local endpoint and accepts independent connections.
 */

#ifndef XOS_IPC_LISTENER_H
#define XOS_IPC_LISTENER_H

#include "channel.h"

namespace XOS::Ipc {
namespace Detail {
class NativeListener;
}

/**
 * @brief Owns a bound local endpoint until closed.
 * @details Externally serialize operations on the listener. Once returned, channels are
 *          independently owned and can outlive it.
 */
class Listener final {
public:

    /**
     * @brief Transfers ownership of the bound endpoint.
     * @param other Source listener, left closed.
     */
    Listener(Listener&& other) noexcept;

    /**
     * @brief Releases the current endpoint and takes ownership of another.
     * @param other Source listener, left closed when distinct.
     * @return This listener.
     */
    Listener& operator=(Listener&& other) noexcept;

    /**
     * @brief Releases the bound endpoint.
     */
    ~Listener();

    /**
     * @brief Binds and starts listening at an endpoint.
     * @param endpoint Address to publish in the current user scope.
     * @return Listener, address_in_use for a conflicting endpoint, or another error.
     *         Unsupported targets return operation_not_supported.
     */
    [[nodiscard]] static Result<Listener> Bind(const Endpoint& endpoint);

    /**
     * @brief Accepts a connection and hands over its resources.
     * @param deadline Absolute time limit for the attempt.
     * @return Connected channel or an error. The listener remains usable on timed_out.
     */
    [[nodiscard]] Result<Channel> Accept(
        Common::Deadline deadline = Common::Deadline::After(kDefaultTimeout));

    /**
     * @brief Stops accepting and releases the endpoint's listener resources.
     */
    void Close() noexcept;

private:

    friend class TextServer;

    /**
     * @brief Accepts a stream until a deadline or background shutdown.
     * @param deadline Time limit and optional shutdown flag.
     * @return Connected channel or error with the listener still owned.
     */
    [[nodiscard]] Result<Channel> AcceptWithDeadline(Detail::IoDeadline deadline);

    /**
     * @brief Adopts a bound backend.
     * @param native Exclusive ownership of the listening backend.
     */
    explicit Listener(std::unique_ptr<Detail::NativeListener> native) noexcept;

    /**
     * @brief Listener owner, empty after Close.
     */
    std::unique_ptr<Detail::NativeListener> native_;
};

}  // namespace XOS::Ipc

#endif  // XOS_IPC_LISTENER_H
