/**
 * @file event.h
 * @brief Describes connection, protocol and data callbacks.
 */

#ifndef XOS_COMET_EVENT_H
#define XOS_COMET_EVENT_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <system_error>

// Keep the original enumerator available without changing the Windows SDK's ERROR macro.
#ifdef ERROR
#pragma push_macro("ERROR")
#undef ERROR
#define XOS_COMET_RESTORE_ERROR
#endif

namespace XOS::Comet {

/**
 * @brief Event emitted serially on an endpoint's I/O thread.
 */
struct Event {
    /**
     * @brief Identifies which fields and transition the callback describes.
     */
    enum class Kind {
        /**
         * @brief The server bound its local endpoint.
         */
        LISTENING,
        /**
         * @brief The client began a fresh connection attempt.
         */
        CONNECTING,
        /**
         * @brief A transport connection opened or was accepted.
         */
        CONNECTED,
        /**
         * @brief Both endpoints can exchange application frames.
         */
        AUTHENTICATED,
        /**
         * @brief A server rejected authentication, or the client received that rejection.
         */
        AUTH_FAILED,
        /**
         * @brief The client received a string, with embedded nulls preserved.
         */
        TEXT,
        /**
         * @brief The client received arbitrary binary data.
         */
        BINARY,
        /**
         * @brief The client received a ping and queued its pong.
         */
        PING,
        /**
         * @brief The server received the expected pong.
         */
        PONG,
        /**
         * @brief Result of an explicit HELLO probe or an automatic candidate sample.
         */
        HELLO,
        /**
         * @brief The old connection was removed, possibly before authentication.
         */
        DISCONNECTED,
        /**
         * @brief The client will attempt a fresh connection after its configured delay.
         */
        RETRY_SCHEDULED,
        /**
         * @brief The configured client retry allowance is exhausted.
         */
        RETRIES_EXHAUSTED,
        /**
         * @brief A listener or event loop reported an error.
         */
        FAILURE,
        ERROR = FAILURE,
        /**
         * @brief The endpoint has stopped processing network operations.
         */
        STOPPED,
    };

    /**
     * @brief Event discriminator.
     */
    Kind kind_;
    /**
     * @brief Unique connection generation within this endpoint, or zero for endpoint events.
     */
    std::uint64_t connection_id_ = 0;
    /**
     * @brief Authenticated session, or the configured client session. Valid during the callback.
     */
    std::string_view session_id_{};
    /**
     * @brief TEXT or BINARY bytes, valid during the callback.
     */
    std::string_view data_{};
    /**
     * @brief Error on failure; clear for normal shutdown and successful events.
     */
    std::error_code error_{};
    /**
     * @brief Actual local port once bound, or zero until known.
     */
    std::uint16_t local_port_ = 0;
    /**
     * @brief Peer port when known.
     */
    std::uint16_t peer_port_ = 0;
    /**
     * @brief Client retry number, starting at zero for the initial attempt.
     */
    std::uint32_t retry_ = 0;
    /**
     * @brief Configured remote host for a client event, valid during the callback.
     */
    std::string_view peer_host_{};
    /**
     * @brief Measured HELLO round-trip time, excluding time spent in the producer queue.
     */
    std::chrono::microseconds round_trip_{};
    /**
     * @brief True for a temporary candidate measured before selecting the active server.
     */
    bool candidate_ = false;
    /**
     * @brief Zero-based index of the server listener that produced this event.
     */
    std::size_t shard_ = 0;
};

/**
 * @brief Observes borrowed event data synchronously on the asynchronous I/O worker.
 */
using EventHandler = std::function<void(const Event&)>;

}  // namespace XOS::Comet

#ifdef XOS_COMET_RESTORE_ERROR
#pragma pop_macro("ERROR")
#undef XOS_COMET_RESTORE_ERROR
#endif

#endif
