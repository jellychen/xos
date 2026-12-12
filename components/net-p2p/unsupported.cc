/**
 * @file unsupported.cc
 * @brief Keeps the public API linkable on platforms without a UDP QUIC backend.
 */

#include "backend-config.h"

#if !defined(XOS_NET_P2P_HAS_QUIC)

#include "endpoint.h"

#include <exception>

namespace XOS::NetP2p::Detail {

/**
 * @brief Completes the private unique-pointer type for the unsupported build.
 */
class StreamState {};

}  // namespace XOS::NetP2p::Detail

namespace XOS::NetP2p {
namespace {

/**
 * @brief Reports that this build has no UDP QUIC transport.
 * @throws std::system_error Always, with std::errc::operation_not_supported.
 */
[[noreturn]] void ThrowUnsupported() {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    throw std::system_error(std::make_error_code(std::errc::operation_not_supported));
#else
    /*
     * No handle can be constructed in this configuration. Bind always returns an error.
     */
    std::terminate();
#endif
}

}  // namespace

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param options Unused local endpoint settings.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
Endpoint::Endpoint([[maybe_unused]] const EndpointOptions& options) {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param options Unused local endpoint settings.
 * @param secretKey Unused Ed25519 seed.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
Endpoint::Endpoint(
    [[maybe_unused]] const EndpointOptions& options,
    [[maybe_unused]] const SecretKey&       secretKey) {
    ThrowUnsupported();
}

#endif

/**
 * @brief Moves an existing handle.
 * @param other Handle to move from.
 */
Endpoint::Endpoint(Endpoint&& other) noexcept = default;

/**
 * @brief Replaces a handle with another handle.
 * @param other Handle to move from.
 * @return This handle.
 */
Endpoint& Endpoint::operator=(Endpoint&& other) noexcept = default;

/**
 * @brief Releases the handle's resources.
 */
Endpoint::~Endpoint() = default;

/**
 * @brief Supplies an empty ID for the unreachable endpoint handle.
 * @return An empty ID.
 */
EndpointId Endpoint::Id() const noexcept {
    return {};
}

/**
 * @brief Supplies the unset UDP port.
 * @return Zero.
 */
std::uint16_t Endpoint::LocalPort() const noexcept {
    return 0;
}

/**
 * @brief Stops the endpoint. This backend owns no endpoint resources.
 */
void Endpoint::RequestStop() const noexcept {
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param peer Unused peer identity.
 * @param ip Unused numeric destination address.
 * @param port Unused destination UDP port.
 * @param protocol Unused ALPN value.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
Connection Endpoint::Connect(
    [[maybe_unused]] const EndpointId& peer,
    [[maybe_unused]] std::string_view  ip,
    [[maybe_unused]] std::uint16_t     port,
    [[maybe_unused]] std::string_view  protocol) {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param peer Unused peer address and identity.
 * @param protocol Unused ALPN value.
 * @param timeout Unused operation timeout.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
Connection Endpoint::Connect(
    [[maybe_unused]] const PeerAddress&        peer,
    [[maybe_unused]] std::string_view          protocol,
    [[maybe_unused]] std::chrono::milliseconds timeout) {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param peer Unused peer identity.
 * @param ip Unused numeric destination address.
 * @param port Unused destination UDP port.
 * @param protocol Unused ALPN value.
 * @param timeout Unused operation timeout.
 * @param stop Unused operation cancellation token.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
std::optional<Connection> Endpoint::ConnectFor(
    [[maybe_unused]] const EndpointId&         peer,
    [[maybe_unused]] std::string_view          ip,
    [[maybe_unused]] std::uint16_t             port,
    [[maybe_unused]] std::string_view          protocol,
    [[maybe_unused]] std::chrono::milliseconds timeout,
    [[maybe_unused]] StopToken                 stop) {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
std::optional<Connection> Endpoint::Accept() {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param timeout Unused operation timeout.
 * @param stop Unused operation cancellation token.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
std::optional<Connection> Endpoint::AcceptFor(
    [[maybe_unused]] std::chrono::milliseconds timeout,
    [[maybe_unused]] StopToken                 stop) {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param maxWait Unused poll limit.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
void Endpoint::Poll([[maybe_unused]] std::chrono::milliseconds maxWait) {
    ThrowUnsupported();
}

/**
 * @brief Moves an existing handle.
 * @param other Handle to move from.
 */
Connection::Connection(Connection&& other) noexcept = default;

/**
 * @brief Replaces a handle with another handle.
 * @param other Handle to move from.
 * @return This handle.
 */
Connection& Connection::operator=(Connection&& other) noexcept = default;

/**
 * @brief Releases the handle's resources.
 */
Connection::~Connection() = default;

/**
 * @brief Reports that the unreachable connection has no authenticated peer.
 * @return An empty result.
 */
std::optional<EndpointId> Connection::PeerId() const noexcept {
    return std::nullopt;
}

/**
 * @brief Reports that no protocol was negotiated.
 * @return An empty view.
 */
std::string_view Connection::Protocol() const noexcept {
    return {};
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
Progress Connection::Handshake() {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param unidirectional Unused stream direction.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
std::optional<Stream> Connection::OpenStream([[maybe_unused]] bool unidirectional) {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param unidirectional Unused stream direction.
 * @param timeout Unused operation timeout.
 * @param stop Unused operation cancellation token.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
std::optional<Stream> Connection::OpenStreamFor(
    [[maybe_unused]] bool                      unidirectional,
    [[maybe_unused]] std::chrono::milliseconds timeout,
    [[maybe_unused]] StopToken                 stop) {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
std::optional<Stream> Connection::AcceptStream() {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param timeout Unused operation timeout.
 * @param stop Unused operation cancellation token.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
std::optional<Stream> Connection::AcceptStreamFor(
    [[maybe_unused]] std::chrono::milliseconds timeout,
    [[maybe_unused]] StopToken                 stop) {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param code Unused application error code.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
Progress Connection::Close([[maybe_unused]] std::uint64_t code) {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param code Unused application error code.
 * @param timeout Unused operation timeout.
 * @param stop Unused operation cancellation token.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
Progress Connection::CloseFor(
    [[maybe_unused]] std::uint64_t             code,
    [[maybe_unused]] std::chrono::milliseconds timeout,
    [[maybe_unused]] StopToken                 stop) {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param code Unused application error code.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
void Connection::Abort([[maybe_unused]] std::uint64_t code) {
    ThrowUnsupported();
}

/**
 * @brief Moves an existing handle.
 * @param other Handle to move from.
 */
Stream::Stream(Stream&& other) noexcept = default;

/**
 * @brief Replaces a handle with another handle.
 * @param other Handle to move from.
 * @return This handle.
 */
Stream& Stream::operator=(Stream&& other) noexcept = default;

/**
 * @brief Releases the handle's resources.
 */
Stream::~Stream() = default;

/**
 * @brief Supplies an identifier for the unreachable stream handle.
 * @return Zero.
 */
std::uint64_t Stream::Id() const noexcept {
    return 0;
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param output Unused read buffer.
 * @param received Unused read byte count.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
Progress Stream::Read(
    [[maybe_unused]] std::span<std::byte> output,
    [[maybe_unused]] std::size_t&         received) {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param output Unused read buffer.
 * @param received Unused read byte count.
 * @param timeout Unused operation timeout.
 * @param stop Unused operation cancellation token.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
Progress Stream::ReadFor(
    [[maybe_unused]] std::span<std::byte>      output,
    [[maybe_unused]] std::size_t&              received,
    [[maybe_unused]] std::chrono::milliseconds timeout,
    [[maybe_unused]] StopToken                 stop) {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param data Unused write buffer.
 * @param written Unused write byte count.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
Progress Stream::Write(
    [[maybe_unused]] std::span<const std::byte> data,
    [[maybe_unused]] std::size_t&               written) {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param data Unused write buffer.
 * @param written Unused write byte count.
 * @param timeout Unused operation timeout.
 * @param stop Unused operation cancellation token.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
Progress Stream::WriteFor(
    [[maybe_unused]] std::span<const std::byte> data,
    [[maybe_unused]] std::size_t&               written,
    [[maybe_unused]] std::chrono::milliseconds  timeout,
    [[maybe_unused]] StopToken                  stop) {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
void Stream::Finish() {
    ThrowUnsupported();
}

/**
 * @brief Reports that the operation requires a native QUIC backend.
 * @param code Unused application error code.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
void Stream::Reset([[maybe_unused]] std::uint64_t code) {
    ThrowUnsupported();
}

/**
 * @brief Reports that a full write requires a native QUIC backend.
 * @param data Unused input buffer.
 * @param written Unused write byte count.
 * @param timeout Unused operation timeout.
 * @param stop Unused operation cancellation token.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
Progress Stream::WriteAllFor(
    [[maybe_unused]] std::span<const std::byte> data,
    [[maybe_unused]] std::size_t&               written,
    [[maybe_unused]] std::chrono::milliseconds  timeout,
    [[maybe_unused]] StopToken                  stop) {
    ThrowUnsupported();
}

/**
 * @brief Reports that a complete receive requires a native QUIC backend.
 * @param output Unused receive buffer.
 * @param limit Unused receive size limit.
 * @param timeout Unused operation timeout.
 * @param stop Unused operation cancellation token.
 * @return No value is produced.
 * @throws std::system_error With std::errc::operation_not_supported.
 */
Progress Stream::ReadToEndFor(
    [[maybe_unused]] std::vector<std::byte>&   output,
    [[maybe_unused]] std::size_t               limit,
    [[maybe_unused]] std::chrono::milliseconds timeout,
    [[maybe_unused]] StopToken                 stop) {
    ThrowUnsupported();
}

}  // namespace XOS::NetP2p

#endif
