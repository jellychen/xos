/**
 * @file listen-result.h
 * @brief Returns the address and identity of a successfully started listener.
 */

#ifndef XOS_SERVICE_LISTEN_RESULT_H
#define XOS_SERVICE_LISTEN_RESULT_H

#include <cstdint>
#include <system_error>

namespace XOS::Service {

/**
 * @brief Reports the result of starting a server.
 */
struct ListenResult {
    std::uintptr_t  id_   = 0;  ///< Listener identity, valid until closed.
    std::uint16_t   port_ = 0;  ///< Bound port, including the resolved ephemeral port.
    std::error_code error_;     ///< Bind or backend error on failure.

    /**
     * @brief Check whether the listener started.
     * @return True on success.
     */
    explicit operator bool() const noexcept {
        return id_ != 0 && !error_;
    }
};

}  // namespace XOS::Service

#endif  // XOS_SERVICE_LISTEN_RESULT_H
