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
 * @brief Reports a transport completion or partial progress, with ownership of received bytes.
 */
struct IoEvent {
    /**
     * @brief Distinguishes timeouts, progress, and completed socket operations.
     */
    enum class Kind {
        /**
         * @brief No operation completed.
         */
        NONE,
        /**
         * @brief A TCP listener accepted a stream.
         */
        ACCEPT,
        /**
         * @brief A stream or datagram socket received data.
         */
        READ,
        /**
         * @brief A stream sent some bytes and still owns the submitted write.
         */
        WRITE_PROGRESS,
        /**
         * @brief The complete submitted payload was sent.
         */
        WRITE,
    };

    /**
     * @brief Completed operation.
     */
    Kind kind_ = Kind::NONE;
    /**
     * @brief Socket generation.
     */
    std::uintptr_t socket_ = 0;
    /**
     * @brief Newly accepted stream generation.
     */
    std::uintptr_t accepted_ = 0;
    /**
     * @brief Received bytes. Empty means TCP EOF on success.
     */
    std::string data_;
    /**
     * @brief Native error for this operation, if any.
     */
    std::error_code error_;
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_IO_EVENT_H
