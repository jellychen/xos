/**
 * @file bind.cc
 * @brief Implements the portable endpoint factory and address-based convenience calls.
 */

#include "endpoint.h"

#include "backend-config.h"

#include <new>
#include <stdexcept>

namespace XOS::NetP2p {

/**
 * @brief Queries whether the current build supplies UDP QUIC transport.
 * @return True when a native backend is available to try.
 */
bool Endpoint::IsSupported() noexcept {
#if defined(XOS_NET_P2P_HAS_QUIC)
    return true;
#else
    return false;
#endif
}

/**
 * @brief Binds the endpoint and translates failures to portable error codes.
 * @param error Receives the bind status.
 * @param options Address and protocol settings.
 * @return An owned endpoint on success, or an empty result on error.
 */
std::optional<Endpoint> Endpoint::Bind(std::error_code& error, const EndpointOptions& options) {
#if defined(XOS_NET_P2P_HAS_QUIC)
    error.clear();
    try {
        return std::optional<Endpoint>(std::in_place, options);
    } catch (const std::system_error& failure) {
        error = failure.code();
    } catch (const std::invalid_argument&) {
        error = std::make_error_code(std::errc::invalid_argument);
    } catch (const std::bad_alloc&) {
        error = std::make_error_code(std::errc::not_enough_memory);
    } catch (const std::runtime_error&) {
        error = std::make_error_code(std::errc::io_error);
    }
#else
    static_cast<void>(options);
    error = std::make_error_code(std::errc::operation_not_supported);
#endif
    return std::nullopt;
}

/**
 * @brief Uses the address's UDP location and expected identity for a synchronous connection.
 * @param peer Numeric peer address and identity.
 * @param protocol Requested ALPN.
 * @param timeout Maximum wait in milliseconds.
 * @param stop Optional operation token.
 * @return A verified connection, or an empty result on timeout.
 * @throws std::invalid_argument If the address, protocol or timeout is invalid.
 * @throws std::system_error If canceled or a socket operation fails.
 * @throws std::runtime_error If QUIC setup or authentication fails.
 */
std::optional<Connection> Endpoint::ConnectFor(
    const PeerAddress&        peer,
    std::string_view          protocol,
    std::chrono::milliseconds timeout,
    std::stop_token           stop) {
    return ConnectFor(peer.id_, peer.ip_, peer.port_, protocol, timeout, stop);
}

}  // namespace XOS::NetP2p
