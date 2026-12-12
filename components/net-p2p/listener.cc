/**
 * @file listener.cc
 * @brief Binds a portable UDP socket and configures the QUIC listener.
 */

#include "backend-config.h"

#if defined(XOS_NET_P2P_HAS_QUIC)

#include "listener.h"

#include "session.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <stdexcept>
#include <system_error>

#if defined(XOS_NET_P2P_WINSOCK)
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#if __has_include(<mstcpip.h>)
#include <mstcpip.h>
#endif
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#endif

#include <openssl/err.h>
#include <openssl/quic.h>

namespace XOS::NetP2p::Detail {
namespace {

/**
 * @brief Selects an ALPN value shared with the remote endpoint.
 * @param ssl TLS connection owned by OpenSSL.
 * @param selected Receives a pointer to the negotiated ALPN bytes.
 * @param selectedLength Receives the negotiated byte count.
 * @param offered Peer's encoded ALPN list.
 * @param offeredLength Number of bytes in offered.
 * @param userdata Listener that owns the local ALPN preferences.
 * @return An OpenSSL handshake result.
 */
int SelectProtocol(
    SSL*,
    const unsigned char** selected,
    unsigned char*        selectedLength,
    const unsigned char*  offered,
    unsigned int          offeredLength,
    void*                 userdata) noexcept {
    // OpenSSL's negotiation function gives preference to the first argument list.
    const auto&    server   = static_cast<const Listener*>(userdata)->protocols_;
    unsigned char* protocol = nullptr;
    if (SSL_select_next_proto(
            &protocol,
            selectedLength,
            server.data(),
            static_cast<unsigned int>(server.size()),
            offered,
            offeredLength) != OPENSSL_NPN_NEGOTIATED) {
        return SSL_TLSEXT_ERR_ALERT_FATAL;
    }
    *selected = protocol;
    return SSL_TLSEXT_ERR_OK;
}

/**
 * @brief Applies the peer identity policy during TLS certificate verification.
 * @param store OpenSSL verification context for the remote key.
 * @param userdata Unused callback context.
 * @return One for an accepted key, or zero to reject the handshake.
 */
int VerifyPeer(X509_STORE_CTX* store, void*) noexcept {
    // TLS CertificateVerify still proves possession of the supplied key.
    auto* ssl =
        static_cast<SSL*>(X509_STORE_CTX_get_ex_data(store, SSL_get_ex_data_X509_STORE_CTX_idx()));
    if (ssl == nullptr || !ReadId(X509_STORE_CTX_get0_rpk(store))) {
        X509_STORE_CTX_set_error(store, X509_V_ERR_RPK_UNTRUSTED);
        return 0;
    }
    if (SSL_is_server(ssl) == 0) {
        // The client has installed the exact expected key on its connection.
        return X509_verify_cert(store) == 1;
    }
    X509_STORE_CTX_set_error(store, X509_V_OK);
    return 1;
}

/**
 * @brief Configures TLS for Ed25519 raw public keys and ALPN negotiation.
 * @param listener Listener holding inbound protocol preferences.
 * @param key Local private key used for both connection roles.
 * @return Configured OpenSSL context.
 * @throws std::runtime_error If QUIC or the authentication policy is unavailable.
 */
TlsContext MakeContext(Listener& listener, EVP_PKEY* key) {
    // The same socket can initiate and accept connections when configured as a server.
    TlsContext              ctx(SSL_CTX_new(OSSL_QUIC_server_method()));
    constexpr unsigned char kRawPublicKey = TLSEXT_cert_type_rpk;
    if (!ctx || SSL_CTX_use_PrivateKey(ctx.get(), key) != 1 ||
        SSL_CTX_set1_client_cert_type(ctx.get(), &kRawPublicKey, 1) != 1 ||
        SSL_CTX_set1_server_cert_type(ctx.get(), &kRawPublicKey, 1) != 1 ||
        SSL_CTX_set1_sigalgs_list(ctx.get(), "ed25519") != 1 ||
        SSL_CTX_set_num_tickets(ctx.get(), 0) != 1 || SSL_CTX_dane_enable(ctx.get()) != 1) {
        ThrowQuicError("Configure QUIC TLS");
    }
    SSL_CTX_set_session_cache_mode(ctx.get(), SSL_SESS_CACHE_OFF);
    SSL_CTX_set_mode(
        ctx.get(), SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
    SSL_CTX_set_verify(ctx.get(), SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, nullptr);
    SSL_CTX_set_cert_verify_callback(ctx.get(), VerifyPeer, nullptr);
    SSL_CTX_set_alpn_select_cb(ctx.get(), SelectProtocol, &listener);
    return ctx;
}

/**
 * @brief Distinguish unavailable socket features from address and permission errors.
 * @param code Native socket error number, or zero when the backend supplied no details.
 * @return A portable error when the native code has a standard equivalent.
 */
std::error_code SocketError(int code) noexcept {
    if (code == 0) {
        return std::make_error_code(std::errc::io_error);
    }
#if defined(XOS_NET_P2P_WINSOCK)
    switch (code) {
    case WSAEAFNOSUPPORT:
    case WSAEPROTONOSUPPORT:
    case WSAESOCKTNOSUPPORT:
    case WSAENOPROTOOPT:
    case WSAEOPNOTSUPP:      return std::make_error_code(std::errc::operation_not_supported);
    case WSAEADDRINUSE:      return std::make_error_code(std::errc::address_in_use);
    case WSAEADDRNOTAVAIL:   return std::make_error_code(std::errc::address_not_available);
    case WSAEACCES:          return std::make_error_code(std::errc::permission_denied);
    default:                 return {code, std::system_category()};
    }
#else
    if (code == EAFNOSUPPORT || code == EPROTONOSUPPORT || code == ENOSYS || code == EOPNOTSUPP ||
        code == ENOPROTOOPT) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    return {code, std::generic_category()};
#endif
}

/**
 * @brief Read the native socket error before OpenSSL cleanup can overwrite it.
 * @return The error recorded by the BIO or the thread's last socket error.
 */
std::error_code ReadSocketError() noexcept {
#if defined(XOS_NET_P2P_WINSOCK)
    const int fallback = WSAGetLastError();
#else
    const int fallback = errno;
#endif
    const auto error = ERR_peek_error();
    ERR_clear_error();
    return SocketError(ERR_SYSTEM_ERROR(error) ? ERR_GET_REASON(error) : fallback);
}

/**
 * @brief Creates and binds a socket before transferring it to a datagram BIO.
 * @param address Numeric local socket address.
 * @param socket Receives the socket descriptor owned by the returned BIO.
 * @return An owning BIO ready to be transferred to OpenSSL.
 * @throws std::runtime_error If binding or BIO setup fails.
 */
BIO* BindSocket(const BIO_ADDR* address, int& socket) {
    // Use OpenSSL's socket configuration and Winsock initialization across platforms.
    const int family = BIO_ADDR_family(address);
    ERR_clear_error();
    socket = BIO_socket(family, SOCK_DGRAM, IPPROTO_UDP, 0);
    if (socket == -1) {
        throw std::system_error(ReadSocketError(), "Create UDP socket");
    }
#if defined(XOS_NET_P2P_WINSOCK)
    // The listener shares its UDP socket among peers. An ICMP error for one
    // destination must not surface as a receive-side reset for the socket.
    const auto native      = static_cast<SOCKET>(static_cast<unsigned int>(socket));
    BOOL       reportReset = FALSE;
    DWORD      ignored     = 0;
    if (WSAIoctl(
            native,
            SIO_UDP_CONNRESET,
            &reportReset,
            sizeof(reportReset),
            nullptr,
            0,
            &ignored,
            nullptr,
            nullptr) == SOCKET_ERROR) {
        const int error = WSAGetLastError();
        BIO_closesocket(socket);
        throw std::system_error(SocketError(error), "Configure QUIC UDP reset handling");
    }
#endif
#if defined(AF_INET6) && defined(IPV6_V6ONLY) && !defined(OPENSSL_NO_IPV6)
    if (family == AF_INET6) {
        // Avoid platform-dependent handling of IPv4-mapped addresses on an IPv6 listener.
        const int only = 1;
#if defined(XOS_NET_P2P_WINSOCK)
        if (setsockopt(
                native,
                IPPROTO_IPV6,
                IPV6_V6ONLY,
                reinterpret_cast<const char*>(&only),
                sizeof(only)) != 0) {
            const int error = WSAGetLastError();
            BIO_closesocket(socket);
            throw std::system_error(SocketError(error), "Set IPv6-only UDP socket");
        }
#else
        if (setsockopt(socket, IPPROTO_IPV6, IPV6_V6ONLY, &only, sizeof(only)) != 0) {
            const int error = errno;
            BIO_closesocket(socket);
            throw std::system_error(SocketError(error), "Set IPv6-only UDP socket");
        }
#endif
    }
#endif

    // BIO_bind records the native bind error before any socket cleanup can overwrite it.
    ERR_clear_error();
    if (BIO_bind(socket, address, 0) != 1) {
        const auto error = ReadSocketError();
        BIO_closesocket(socket);
        throw std::system_error(error, "Bind QUIC UDP socket");
    }
    if (BIO_socket_nbio(socket, 1) != 1) {
        BIO_closesocket(socket);
        ThrowQuicError("Configure nonblocking QUIC UDP socket");
    }
    BIO* bio = BIO_new_dgram(socket, BIO_CLOSE);
    if (bio == nullptr) {
        BIO_closesocket(socket);
        ThrowQuicError("Create QUIC UDP BIO");
    }
    return bio;
}

}  // namespace

/**
 * @brief Builds a UDP socket address without resolving hostnames.
 * @param ip Numeric IPv4 or unscoped IPv6 address.
 * @param port Host-order UDP port.
 * @return Owned OpenSSL socket address.
 * @throws std::invalid_argument If ip cannot be used as a numeric address.
 * @throws std::system_error If the address family is unavailable.
 * @throws std::runtime_error If OpenSSL cannot create the address.
 */
BioAddress MakeAddress(std::string_view ip, std::uint16_t port) {
    // Reject embedded nulls and avoid allocating for the bounded address string.
    constexpr std::size_t              kAddressCapacity = 46;
    std::array<char, kAddressCapacity> text{};
    if (ip.empty() || ip.size() >= text.size() || ip.find('\0') != ip.npos) {
        throw std::invalid_argument("Expected a numeric IPv4 or unscoped IPv6 address");
    }
    std::copy(ip.begin(), ip.end(), text.begin());

    /*
     * Keep IPv4 available on SDKs with no IPv6 definitions or IPv6-only socket mode.
     * The longest unscoped IPv6 address occupies 16 network-order bytes.
     */
    int                                                     family = AF_INET;
    std::size_t                                             size   = sizeof(in_addr);
    alignas(std::max_align_t) std::array<unsigned char, 16> raw{};
    if (ip.find(':') != ip.npos) {
#if defined(AF_INET6) && defined(IPV6_V6ONLY) && !defined(OPENSSL_NO_IPV6)
        family = AF_INET6;
        size   = sizeof(in6_addr);
        static_assert(sizeof(in6_addr) == 16);
#else
        throw std::system_error(std::make_error_code(std::errc::operation_not_supported));
#endif
    }
    const int parsed = inet_pton(family, text.data(), raw.data());
    if (parsed < 0) {
        throw std::system_error(std::make_error_code(std::errc::operation_not_supported));
    }
    if (parsed == 0) {
        throw std::invalid_argument("Expected a numeric IPv4 or unscoped IPv6 address");
    }
    BioAddress address(BIO_ADDR_new());
    if (!address || BIO_ADDR_rawmake(address.get(), family, raw.data(), size, htons(port)) != 1) {
        ThrowQuicError("Create UDP address");
    }
    return address;
}

/**
 * @brief Extracts the raw public key used as the endpoint identity.
 * @param key Borrowed key from OpenSSL, possibly null.
 * @return An identity for Ed25519 keys, or an empty result otherwise.
 */
std::optional<EndpointId> ReadId(EVP_PKEY* key) noexcept {
    if (key == nullptr || EVP_PKEY_is_a(key, "ED25519") != 1) {
        return std::nullopt;
    }
    // Reject any parameter or type that cannot produce a complete Ed25519 key.
    EndpointId  result;
    std::size_t size = result.bytes_.size();
    if (EVP_PKEY_get_raw_public_key(key, result.bytes_.data(), &size) != 1 ||
        size != result.bytes_.size()) {
        return std::nullopt;
    }
    return result;
}

/**
 * @brief Adds an ALPN value to a TLS application protocol list.
 * @param protocol Bytes to advertise.
 * @param encoded Destination wire-format list.
 * @throws std::invalid_argument If the protocol or extension cannot be encoded.
 */
void AppendProtocol(std::string_view protocol, std::vector<unsigned char>& encoded) {
    // Leave room for the TLS extension and protocol-list length fields.
    constexpr std::size_t kMaxAlpnList = 65'529;
    if (protocol.empty() || protocol.size() > 255 ||
        encoded.size() + protocol.size() + 1 > kMaxAlpnList) {
        throw std::invalid_argument("Invalid TLS ALPN identifier or list length");
    }
    encoded.push_back(static_cast<unsigned char>(protocol.size()));
    encoded.insert(encoded.end(), protocol.begin(), protocol.end());
}

/**
 * @brief Creates the shared socket, listener, and TLS settings in release order.
 * @param options Local address and inbound protocol preferences.
 * @param key Owned local keypair.
 * @throws std::invalid_argument If the local address or ALPN list is invalid.
 * @throws std::runtime_error If QUIC TLS or the UDP socket cannot be initialized.
 */
Listener::Listener(const EndpointOptions& options, KeyHandle&& key) {
    ERR_clear_error();
    const auto id = ReadId(key.get());
    if (!id) {
        ThrowQuicError("Read local Ed25519 key");
    }
    id_ = *id;
    for (const auto& protocol : options.protocols_) {
        AppendProtocol(protocol, protocols_);
    }

    // Configure the context before allocating any socket resources.
    const auto address = MakeAddress(options.bind_ip_, options.bind_port_);
    const auto context = MakeContext(*this, key.get());
    handle_.reset(SSL_new_listener(context.get(), 0));
    if (!handle_) {
        ThrowQuicError("Create QUIC listener");
    }
    family_  = BIO_ADDR_family(address.get());
    BIO* bio = BindSocket(address.get(), socket_);
    SSL_set_bio(handle_.get(), bio, bio);

    // Query the actual local port after binding, including ephemeral port allocation.
    BioAddress      bound(BIO_ADDR_new());
    BIO_sock_info_u info{};
    info.addr = bound.get();
    if (!bound || BIO_sock_info(socket_, BIO_SOCK_INFO_ADDRESS, &info) != 1 ||
        SSL_set_blocking_mode(handle_.get(), 0) != 1) {
        ThrowQuicError("Configure QUIC listener");
    }
    port_ = ntohs(BIO_ADDR_rawport(bound.get()));

    // Client-only endpoints share the same UDP socket without accepting incoming handshakes.
    if (!protocols_.empty() && SSL_listen(handle_.get()) != 1) {
        ThrowQuicError("Start QUIC listener");
    }
}

/**
 * @brief Polls the UDP socket until I/O readiness or a QUIC timer expires.
 * @param listener UDP socket and transport engine to poll.
 * @param maxWait Upper bound for the wait in milliseconds.
 * @param stop Optional operation cancellation token.
 * @throws std::invalid_argument If maxWait is negative.
 * @throws std::runtime_error If QUIC timer lookup or socket polling fails.
 */
static void
WaitForEvents(const Listener& listener, std::chrono::milliseconds maxWait, StopToken stop) {
    using namespace std::chrono;
    if (maxWait < milliseconds::zero()) {
        throw std::invalid_argument("Endpoint wait cannot be negative");
    }
    if (maxWait == milliseconds::zero()) {
        return;
    }
    // Bound the time before narrowing it to the platform poll API's integer type.
    auto    wait = std::min(maxWait, milliseconds(INT_MAX));
    timeval timer{};
    int     infinite = 0;
    if (SSL_get_event_timeout(listener.handle_.get(), &timer, &infinite) != 1) {
        ThrowQuicError("Read QUIC event deadline");
    }
    if (!infinite && timer.tv_sec <= INT_MAX / 1000) {
        wait =
            std::min(wait, ceil<milliseconds>(seconds(timer.tv_sec) + microseconds(timer.tv_usec)));
    }
    if (!listener.handshake_deadlines_.empty()) {
        const auto deadline = listener.handshake_deadlines_.begin()->first;
        wait                = std::min(wait, ceil<milliseconds>(deadline - steady_clock::now()));
    }
    if (wait <= milliseconds::zero()) {
        return;
    }

    if (!listener.wakeup_) {
        listener.wakeup_.emplace(listener.family_);
    }
    const auto& wakeup = *listener.wakeup_;

    // Poll for writability only when the transport reports that it is blocked on output.
    short events = SSL_net_read_desired(listener.handle_.get()) != 0 ? POLLIN : 0;
    if (SSL_net_write_desired(listener.handle_.get()) != 0) {
        events |= POLLOUT;
    }
#if defined(XOS_NET_P2P_WINSOCK)
    const auto native = [](int descriptor) {
        return static_cast<SOCKET>(static_cast<unsigned int>(descriptor));
    };
    WSAPOLLFD descriptors[] = {
        {   native(listener.socket_), events, 0},
        {native(wakeup.Descriptor()), POLLIN, 0},
    };
#else
    pollfd descriptors[] = {
        {   listener.socket_, events, 0},
        {wakeup.Descriptor(), POLLIN, 0},
    };
#endif
    int result = 0;
    int error  = 0;
    {
        // Registering with a stopped token invokes the callback immediately.
        const auto                                   notify = [&wakeup] { wakeup.Signal(); };
        const Common::StopCallback<decltype(notify)> endpointStop(
            listener.stop_.get_token(), notify);
        const Common::StopCallback<decltype(notify)> operationStop(stop, notify);
#if defined(XOS_NET_P2P_WINSOCK)
        result = WSAPoll(descriptors, 2, static_cast<int>(wait.count()));
        if (result == SOCKET_ERROR) {
            error = WSAGetLastError();
        }
#else
        result = poll(descriptors, 2, static_cast<int>(wait.count()));
        if (result < 0) {
            error = errno;
        }
#endif
    }
    // Both callbacks have completed or been unregistered. Drain only after a stop,
    // so a successful network wait needs no extra read from the wakeup descriptor.
    if (listener.stop_.stop_requested() || stop.stop_requested()) {
        wakeup.Drain();
    }
#if defined(XOS_NET_P2P_WINSOCK)
    if (result == SOCKET_ERROR && error != WSAEINTR) {
        throw std::system_error(error, std::system_category(), "Poll QUIC UDP socket");
    }
#else
    if (result < 0 && error != EINTR) {
        throw std::system_error(error, std::generic_category(), "Poll QUIC UDP socket");
    }
#endif
    if (result > 0 && ((descriptors[0].revents & POLLNVAL) != 0 ||
                       (descriptors[1].revents & (POLLNVAL | POLLERR | POLLHUP)) != 0)) {
        throw std::runtime_error("QUIC poll could not use its socket or wakeup descriptor");
    }
}

/**
 * @brief Fails operations on a stopped endpoint or token.
 * @param listener Endpoint to check.
 * @param stop Optional operation token.
 * @throws std::system_error If cancellation has been requested.
 */
void CheckStopped(const Listener& listener, StopToken stop) {
    if (listener.stop_.stop_requested() || stop.stop_requested()) {
        throw std::system_error(std::make_error_code(std::errc::operation_canceled));
    }
}

/**
 * @brief Drives transport events and checks cancellation around the socket wait.
 * @param listener Endpoint to drive.
 * @param maxWait Maximum socket wait in milliseconds.
 * @param stop Optional operation token.
 * @throws std::invalid_argument If maxWait is negative.
 * @throws std::system_error If canceled or polling fails.
 * @throws std::runtime_error If QUIC event processing fails.
 */
void PollListener(Listener& listener, std::chrono::milliseconds maxWait, StopToken stop) {
    CheckStopped(listener, stop);
    ERR_clear_error();
    WaitForEvents(listener, maxWait, stop);
    CheckStopped(listener, stop);
    if (SSL_handle_events(listener.handle_.get()) != 1) {
        ThrowQuicError("Process QUIC events");
    }
    // Expiry is independent of whether the application polls an individual connection.
    if (!listener.handshake_deadlines_.empty()) {
        const auto now = std::chrono::steady_clock::now();
        while (!listener.handshake_deadlines_.empty() &&
               listener.handshake_deadlines_.begin()->first <= now) {
            listener.handshake_deadlines_.begin()->second->ExpireHandshake(now);
        }
    }
}

}  // namespace XOS::NetP2p::Detail

#endif
