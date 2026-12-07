/**
 * @file websocket-session.h
 * @brief libcurl WebSocket transport and frame assembly.
 */

#ifndef NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_SESSION_H
#define NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_SESSION_H

#include "../../core/stop-token.h"
#include "../../core/curl-support.h"
#include "../../core/payload-reservation.h"
#include "websocket-message.h"
#include "websocket-options.h"

#include <array>
#include <atomic>
#include <deque>
#include <mutex>
#include <string_view>

namespace Net::Detail {

/**
 * @brief Wraps one libcurl WebSocket transport and assembles incoming messages.
 */
class WebSocketSession final {
public:

    using TimePoint = std::chrono::steady_clock::time_point;

    /**
     * @brief Configure a socket transport and begin or finish its upgrade.
     * @param url Absolute URL or request path accepted by this operation.
     * @param options Operation or session settings.
     * @param reactor The assigned libcurl I/O worker or its Multi handle.
     * @param stop Cancellation signal for a blocking upgrade.
     */
    WebSocketSession(
        std::string_view        url,
        const WebSocketOptions& options,
        std::shared_ptr<CURLM>  reactor = {},
        Net::StopToken        stop    = {});

    /**
     * @brief Borrow the easy handle while the upgrade is pending.
     * @return Borrowed upgrade handle, or null after the upgrade finishes.
     */
    [[nodiscard]] CURL* UpgradeHandle() const noexcept;

    /**
     * @brief Validate the 101 response and publish the active connection.
     * @param result Final libcurl result code.
     */
    void CompleteUpgrade(CURLcode result);

    /**
     * @brief Describe the socket and requested readiness events for polling.
     * @param interests Read and write readiness bits to watch.
     * @return Descriptor with the supplied readiness mask.
     */
    [[nodiscard]] curl_waitfd PollSocket(short interests) const noexcept;

    /**
     * @brief Check whether the session currently accepts WebSocket traffic.
     * @return True while the connection is open for application traffic.
     */
    [[nodiscard]] bool IsOpen() const noexcept;

    /**
     * @brief Validate and write a complete frame with the configured send deadline.
     * @param payload Frame payload bytes; asynchronous calls copy them before returning.
     * @param flags libcurl WebSocket frame type flags.
     */
    void Send(std::string_view payload, unsigned int flags);

    /**
     * @brief Read the next complete WebSocket event.
     * @param timeout Operation time budget in milliseconds.
     * @return Owning message containing bytes or a peer close notification.
     */
    [[nodiscard]] WebSocketMessage Receive(std::chrono::milliseconds timeout);

    /**
     * @brief Send a ping and wait for its pong.
     * @param payload Frame payload bytes; asynchronous calls copy them before returning.
     */
    void Ping(std::string_view payload);

    /**
     * @brief Send a close frame and wait for the peer's confirmation.
     * @param code WebSocket wire close status.
     * @param reason Optional UTF-8 close reason.
     * @return The close notification returned by the peer.
     */
    [[nodiscard]] WebSocketMessage Close(std::uint16_t code, std::string_view reason);

    /**
     * @brief Check payload encoding and the size limit for the requested frame.
     * @param payload Frame payload bytes; asynchronous calls copy them before returning.
     * @param flags libcurl WebSocket frame type flags.
     * @param maxSize Maximum accepted message size in bytes.
     * @throws std::exception If the payload is oversized or invalid for its frame type.
     */
    static void ValidateSend(std::string_view payload, unsigned int flags, std::size_t maxSize);

    /**
     * @brief Encode a validated status and close reason for the wire.
     * @param code WebSocket wire close status.
     * @param reason Optional UTF-8 close reason.
     * @return Close payload in network byte order.
     * @throws std::invalid_argument If the status or reason violates WebSocket close rules.
     */
    [[nodiscard]] static std::string EncodeClose(
        std::optional<std::uint16_t> code,
        std::string_view             reason);

    /**
     * @brief Read available frame data without waiting on the socket.
     * @param progress Set when a read can make further progress without waiting.
     * @param received Set if libcurl delivered any frame data during this call.
     * @param pong Set to the latest complete Ping payload that needs a reply.
     * @return Complete message, or no message if more data is needed.
     */
    [[nodiscard]] std::optional<WebSocketMessage>
    TryReceiveEvent(bool& progress, bool& received, std::optional<std::string>& pong);

    /**
     * @brief Expose the read deadline to the asynchronous reactor that owns the session.
     * @return Absolute assembly deadline, or the maximum time point when between messages.
     */
    [[nodiscard]] TimePoint MessageDeadline() const noexcept;

    /**
     * @brief Advance a frame write without waiting on the socket.
     * @param payload Frame payload bytes; asynchronous calls copy them before returning.
     * @param flags libcurl WebSocket frame type flags.
     * @return True after all bytes of the outgoing frame have been sent.
     */
    [[nodiscard]] bool TrySendEvent(std::string_view& payload, unsigned int flags);

    /**
     * @brief Drop the transport and wake operations waiting on the connection.
     */
    void Disconnect() noexcept;

private:

    /**
     * @brief Close the transport and wake waiters without acquiring the reader lock.
     */
    void DropTransport() noexcept;

    /**
     * @brief Clear fragmented messages and the synchronous receive queue on the read side.
     * @pre The caller holds the reader lock or runs on the asynchronous reactor.
     */
    void DiscardIncoming() noexcept;

    /**
     * @brief Retain the easy handle while a socket operation is active.
     * @param allowClosing Whether the operation may continue after a close has started.
     * @return Shared lifetime handle for the live libcurl transport.
     */
    [[nodiscard]] std::shared_ptr<CURL> Connection(bool allowClosing) const;

    /**
     * @brief Wait for requested readiness events or the deadline.
     * @param poll Multi handle used to wait for socket readiness.
     * @param events Read and write readiness bits to wait for.
     * @param deadline Absolute time on the steady clock.
     * @param allowClosing Whether the operation may continue after a close has started.
     */
    void Wait(CURLM* poll, short events, TimePoint deadline, bool allowClosing);

    /**
     * @brief Write available bytes and advance the remaining payload view.
     * @param handle Borrowed libcurl easy handle.
     * @param payload Frame payload bytes; asynchronous calls copy them before returning.
     * @param flags libcurl WebSocket frame type flags.
     * @return True when the current frame has been fully written.
     */
    [[nodiscard]] bool SendChunk(CURL* handle, std::string_view& payload, unsigned int flags);

    /**
     * @brief Write a complete frame before its deadline.
     * @param payload Frame payload bytes; asynchronous calls copy them before returning.
     * @param flags libcurl WebSocket frame type flags.
     * @param deadline Absolute time on the steady clock.
     * @param allowClosing Whether the operation may continue after a close has started.
     */
    void
    SendFrame(std::string_view payload, unsigned int flags, TimePoint deadline, bool allowClosing);

    /**
     * @brief Reply to a peer close and release the transport even if the reply fails.
     * @param message Peer close code and reason to use in the reply.
     * @param deadline Absolute deadline for sending the reply.
     * @pre The caller holds the reader lock.
     * @throws Error If the reply cannot be sent before its deadline or the transport fails.
     */
    void ReplyToPeerClose(const WebSocketMessage& message, TimePoint deadline);

    /**
     * @brief Reassemble frames and optionally wait for a complete message.
     * @param deadline Absolute time on the steady clock.
     * @param allowClosing Whether the operation may continue after a close has started.
     * @param progress Set when a read can make further progress without waiting.
     * @param received Optional flag set when libcurl delivers any frame data.
     * @param pong Optional storage for the latest Ping payload in nonblocking mode.
     * @return Complete message, or no message when nonblocking work must yield.
     */
    [[nodiscard]] std::optional<WebSocketMessage> ReadMessage(
        TimePoint                   deadline,
        bool                        allowClosing,
        bool*                       progress = nullptr,
        bool*                       received = nullptr,
        std::optional<std::string>* pong     = nullptr);

    /**
     * @brief Owned configuration for the session, connection or request.
     */
    WebSocketOptions options_;

    /**
     * @brief Configured header fields.
     */
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers_{
        nullptr,
        curl_slist_free_all};

    /**
     * @brief Dedicated read poller for a synchronous WebSocket session.
     */
    MultiHandle read_poll_{nullptr, curl_multi_cleanup};

    /**
     * @brief Dedicated write poller for a synchronous WebSocket session.
     */
    MultiHandle write_poll_{nullptr, curl_multi_cleanup};

    /**
     * @brief Native socket borrowed from the attached easy handle.
     */
    curl_socket_t socket_ = CURL_SOCKET_BAD;

    /**
     * @brief Error buffer kept valid while libcurl performs the upgrade.
     */
    std::array<char, CURL_ERROR_SIZE> upgrade_error_{};

    /**
     * @brief Easy handle owned until the upgrade completes.
     */
    std::shared_ptr<CURL> upgrade_;

    /**
     * @brief Easy handle owned for the lifetime of the transfer or active socket.
     */
    std::shared_ptr<CURL> handle_;

    /**
     * @brief Whether a synchronous close handshake has started.
     */
    std::atomic<bool> closing_ = false;

    /**
     * @brief Serializes readers and protects the message reassembly state.
     */
    std::timed_mutex read_mutex_;

    /**
     * @brief Serializes outgoing frame writes for a synchronous session.
     */
    std::timed_mutex write_mutex_;

    /**
     * @brief Prevents concurrent calls on the same libcurl easy handle.
     */
    std::mutex curl_mutex_;

    /**
     * @brief Process-wide receive allowance owned by this session's buffered data.
     */
    PayloadReservation incoming_reservation_;

    /**
     * @brief Absolute deadline for the message currently being assembled.
     */
    TimePoint message_deadline_ = TimePoint::max();

    /**
     * @brief Data accumulated for an incomplete application message.
     */
    std::string partial_message_;

    /**
     * @brief Payload accumulated for an incomplete control frame.
     */
    std::string partial_control_;

    /**
     * @brief Application messages buffered while a synchronous ping awaited its pong.
     */
    std::deque<WebSocketMessage> pending_;

    /**
     * @brief Total payload bytes currently queued for this connection.
     */
    std::size_t pending_bytes_ = 0;
};

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_SESSION_H
