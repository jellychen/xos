/**
 * @file listener.h
 * @brief Declares the private UDP listener and shared TLS configuration.
 */

#ifndef XOS_NET_P2P_LISTENER_H
#define XOS_NET_P2P_LISTENER_H

#include "endpoint.h"
#include "quic.h"
#include "wakeup.h"

#include <map>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace XOS::NetP2p::Detail {

class Session;

/**
 * @brief Orders outstanding handshake deadlines by monotonic time.
 */
using HandshakeDeadlines = std::multimap<std::chrono::steady_clock::time_point, Session*>;

/**
 * @brief Owns the QUIC listener and the socket backing its child connections.
 */
class Listener {
public:

    /**
     * @brief Creates the listener and installs the endpoint identity.
     * @param options Local socket and inbound protocol parameters.
     * @param key Owned Ed25519 keypair.
     * @throws std::invalid_argument If the configuration is invalid.
     * @throws std::runtime_error If TLS configuration or binding fails.
     */
    Listener(const EndpointOptions& options, KeyHandle&& key);

    /**
     * @brief Keeps the encoded ALPN preferences alive for the TLS callback.
     */
    std::vector<unsigned char> protocols_;

    /**
     * @brief Stores the endpoint's local identity.
     */
    EndpointId id_;

    /**
     * @brief Stores the socket's address family.
     */
    int family_ = 0;

    /**
     * @brief Observes the UDP socket owned by the listener's datagram BIO.
     */
    int socket_ = -1;

    /**
     * @brief Stores the bound UDP port in host byte order.
     */
    std::uint16_t port_ = 0;

    /**
     * @brief Owns the listener and its BIO. Released before the callback data.
     */
    QuicHandle handle_;

    /**
     * @brief Records a cross-thread request to terminate endpoint operations.
     */
    StopSource stop_;

    /**
     * @brief Interrupts a blocking wait. Constructed only on the event-loop thread.
     */
    mutable std::optional<Wakeup> wakeup_;

    /**
     * @brief Tracks sessions with pending application handshake deadlines.
     * @details Each session removes its entry before destruction.
     */
    HandshakeDeadlines handshake_deadlines_;
};

/**
 * @brief Creates a socket address from a numeric IP and UDP port.
 * @param ip Numeric IPv4 or unscoped IPv6 address.
 * @param port UDP port in host byte order.
 * @return Owned socket address.
 * @throws std::invalid_argument If the address is invalid.
 * @throws std::system_error If the requested address family is unavailable.
 * @throws std::runtime_error If the socket address cannot be allocated.
 */
[[nodiscard]] BioAddress MakeAddress(std::string_view ip, std::uint16_t port);

/**
 * @brief Extracts an Ed25519 public identity.
 * @param key Borrowed OpenSSL public key, possibly null.
 * @return The extracted identity or an empty result for any other key type.
 */
[[nodiscard]] std::optional<EndpointId> ReadId(EVP_PKEY* key) noexcept;

/**
 * @brief Adds a single length-prefixed ALPN value to a wire-format list.
 * @param protocol A 1-to-255 byte protocol identifier.
 * @param encoded Destination ALPN list.
 * @throws std::invalid_argument If the identifier or resulting list is too large.
 */
void AppendProtocol(std::string_view protocol, std::vector<unsigned char>& encoded);

/**
 * @brief Rejects I/O after a stop request.
 * @param listener Endpoint cancellation state.
 * @param stop Optional operation cancellation token.
 * @throws std::system_error If cancellation was requested.
 */
void CheckStopped(const Listener& listener, StopToken stop = {});

/**
 * @brief Processes socket readiness and protocol deadlines.
 * @param listener Endpoint socket and transport engine.
 * @param maxWait Maximum wait in milliseconds.
 * @param stop Optional operation cancellation token.
 * @throws std::invalid_argument If maxWait is negative.
 * @throws std::system_error If canceled or the socket wait fails.
 * @throws std::runtime_error If QUIC event processing fails.
 */
void PollListener(Listener& listener, std::chrono::milliseconds maxWait, StopToken stop = {});

/**
 * @brief Indicates what to do after a nonblocking attempt.
 */
enum class RetryAction {
    /**
     * @brief The requested operation is complete.
     */
    COMPLETE,
    /**
     * @brief Transport events must make progress before the next attempt.
     */
    WAIT,
    /**
     * @brief Bytes were transferred and the next part can be attempted immediately.
     */
    CONTINUE,
};

/**
 * @brief Runs attempts within a shared deadline, waiting only on transport backpressure.
 * @tparam Operation Callable that reports how to continue after one attempt.
 * @param listener Endpoint used by the operation.
 * @param timeout Total time to wait, in milliseconds.
 * @param stop Optional operation cancellation token.
 * @param operation Callable to retry while the deadline permits.
 * @return True upon completion, or false on timeout.
 * @throws std::invalid_argument If timeout is negative.
 * @throws std::system_error If canceled or the socket wait fails.
 * @throws std::runtime_error If the transport operation fails.
 */
template <typename Operation>
bool RetryOperation(
    Listener&                 listener,
    std::chrono::milliseconds timeout,
    StopToken                 stop,
    Operation                 operation) {
    using namespace std::chrono;
    if (timeout < milliseconds::zero()) {
        throw std::invalid_argument("QUIC operation timeout cannot be negative");
    }

    // Computing elapsed time avoids overflowing an absolute deadline.
    const auto start = steady_clock::now();
    for (;;) {
        CheckStopped(listener, stop);
        const auto action = operation();
        if (action == RetryAction::COMPLETE) {
            return true;
        }
        const auto elapsed = duration_cast<milliseconds>(steady_clock::now() - start);
        if (elapsed >= timeout) {
            return false;
        }
        if (action == RetryAction::WAIT) {
            PollListener(listener, timeout - elapsed, stop);
            if (duration_cast<milliseconds>(steady_clock::now() - start) >= timeout) {
                return false;
            }
        }
    }
}

/**
 * @brief Waits until a predicate reports success or the shared deadline expires.
 * @tparam Operation Callable that returns true on completion.
 * @param listener Endpoint used by the operation.
 * @param timeout Maximum wait in milliseconds.
 * @param stop Optional operation cancellation token.
 * @param operation Callable to retry after transport events.
 * @return True on completion, or false on timeout.
 * @throws std::invalid_argument If timeout is negative.
 * @throws std::system_error If canceled or the socket wait fails.
 * @throws std::runtime_error If the transport operation fails.
 */
template <typename Operation>
bool RetryUntil(
    Listener&                 listener,
    std::chrono::milliseconds timeout,
    StopToken                 stop,
    Operation                 operation) {
    return RetryOperation(listener, timeout, stop, [&] {
        return operation() ? RetryAction::COMPLETE : RetryAction::WAIT;
    });
}

}  // namespace XOS::NetP2p::Detail

#endif
