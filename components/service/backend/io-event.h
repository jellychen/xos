/**
 * @file io-event.h
 * @brief Defines the transport completions delivered to the service loop.
 */

#ifndef XOS_SERVICE_BACKEND_IO_EVENT_H
#define XOS_SERVICE_BACKEND_IO_EVENT_H

#include <cstdint>
#include <string>
#include <system_error>

namespace XOS::Service::Detail {

/**
 * @brief Reports one completed operation, with ownership of received bytes.
 */
struct IoEvent {
    /**
     * @brief Distinguishes timeouts from completed socket operations.
     */
    enum class Kind {
        NONE,    ///< No operation completed.
        ACCEPT,  ///< A TCP listener accepted a stream.
        READ,    ///< A stream or datagram socket received data.
        WRITE,   ///< The complete submitted payload was sent.
    };

    Kind            kind_     = Kind::NONE;  ///< Completed operation.
    std::uintptr_t  socket_   = 0;           ///< Socket generation.
    std::uintptr_t  accepted_ = 0;           ///< Newly accepted stream generation.
    std::string     data_;                   ///< Received bytes. Empty means TCP EOF on success.
    std::error_code error_;                  ///< Native error for this operation, if any.
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_IO_EVENT_H
