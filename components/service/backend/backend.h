/**
 * @file backend.h
 * @brief Defines the socket operation contract shared by readiness and completion backends.
 */

#ifndef XOS_SERVICE_BACKEND_BACKEND_H
#define XOS_SERVICE_BACKEND_BACKEND_H

#include "io-event.h"
#include "../service.h"

#include <memory>

namespace XOS::Service::Detail {

/**
 * @brief Owns sockets and drives one read and one write at a time per socket.
 * @details Except for Wake, calls run on the event loop thread. Each successful submission produces
 *          exactly one event unless the socket is closed. Socket IDs are never reused.
 */
class Backend {
public:

    /**
     * @brief Cancel outstanding operations and release all sockets.
     */
    virtual ~Backend() = default;

    /**
     * @brief Bind a native TCP listener or UDP socket.
     * @param endpoint Local bind address and requested port.
     * @param datagram Selects UDP instead of TCP.
     * @param id Receives the new socket ID on success.
     * @param port Receives the bound port on success.
     * @return Error on failure.
     */
    virtual std::error_code
    Bind(const Endpoint& endpoint, bool datagram, std::uintptr_t& id, std::uint16_t& port) = 0;

    /**
     * @brief Submit an accept, stream read, or datagram receive.
     * @param id Live socket with no outstanding read.
     * @return Error when the operation could not be submitted.
     */
    virtual std::error_code Read(std::uintptr_t id) = 0;

    /**
     * @brief Submit a full stream write or a reply to the last received datagram.
     * @param id Live socket with no outstanding write.
     * @param data Owned nonempty payload.
     * @return Error when the operation could not be submitted.
     */
    virtual std::error_code Write(std::uintptr_t id, std::string&& data) = 0;

    /**
     * @brief Wait for a completion, partial write progress or the supplied timeout.
     * @param timeoutMs Nonnegative wait in milliseconds.
     * @param event Output operation, reset by the caller before every wait.
     * @return Error if the event queue itself failed.
     */
    virtual std::error_code Wait(int timeoutMs, IoEvent& event) = 0;

    /**
     * @brief Interrupt a current or upcoming wait without dispatching a socket operation.
     * @details May be called from any thread while the backend is alive.
     */
    virtual void Wake() noexcept = 0;

    /**
     * @brief Close a socket and discard subsequent completions for it.
     * @param id Live socket or zero.
     */
    virtual void Close(std::uintptr_t id) noexcept = 0;
};

/**
 * @brief Construct the platform's native backend.
 * @return Owned backend, or null when the target lacks native server sockets.
 * @throws std::system_error If the native event queue cannot be created.
 */
[[nodiscard]] std::unique_ptr<Backend> CreateBackend();

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_BACKEND_H
