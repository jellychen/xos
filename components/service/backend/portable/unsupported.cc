/**
 * @file unsupported.cc
 * @brief Supplies the same service interface on targets without native inbound sockets.
 */

#include "../../service.h"

namespace XOS::Service {
namespace {

/**
 * @brief Report the absence of a native transport.
 * @return Portable unsupported operation error.
 */
std::error_code Unsupported() noexcept {
    return std::make_error_code(std::errc::operation_not_supported);
}

}  // namespace

/**
 * @brief Completes the public class's private type without creating transport state.
 */
class EventLoop::Impl {};

/**
 * @brief Create an inert loop on a target without listening sockets.
 * @param maxConnections Unused session limit.
 * @param idleTimeout Unused idle timeout.
 */
EventLoop::EventLoop(std::size_t /*maxConnections*/, std::chrono::milliseconds /*idleTimeout*/) {
}

/**
 * @brief Destroy the inert loop.
 */
EventLoop::~EventLoop() = default;

/**
 * @brief Report that HTTP listening is unavailable.
 * @param endpoint Unused bind endpoint.
 * @param handler Unused HTTP handler.
 * @param websocket Unused upgrade handler.
 * @param filter Unused upgrade check.
 * @return An unsupported listener result.
 */
ListenResult EventLoop::ListenHttp(
    const Endpoint& /*endpoint*/,
    const HttpHandler& /*handler*/,
    const WebSocketHandler& /*websocket*/,
    const WebSocketFilter& /*filter*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that WebSocket listening is unavailable.
 * @param endpoint Unused bind endpoint.
 * @param handler Unused WebSocket handler.
 * @param filter Unused upgrade check.
 * @return An unsupported listener result.
 */
ListenResult EventLoop::ListenWebSocket(
    const Endpoint& /*endpoint*/,
    const WebSocketHandler& /*handler*/,
    const WebSocketFilter& /*filter*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that HTTPS listening is unavailable.
 * @param endpoint Unused bind endpoint.
 * @param tls Unused certificate and key paths.
 * @param handler Unused HTTP handler.
 * @param websocket Unused upgrade handler.
 * @param filter Unused upgrade check.
 * @return An unsupported listener result.
 */
ListenResult EventLoop::ListenHttps(
    const Endpoint& /*endpoint*/,
    const TlsOptions& /*tls*/,
    const HttpHandler& /*handler*/,
    const WebSocketHandler& /*websocket*/,
    const WebSocketFilter& /*filter*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that WSS listening is unavailable.
 * @param endpoint Unused bind endpoint.
 * @param tls Unused certificate and key paths.
 * @param handler Unused WebSocket handler.
 * @param filter Unused upgrade check.
 * @return An unsupported listener result.
 */
ListenResult EventLoop::ListenWss(
    const Endpoint& /*endpoint*/,
    const TlsOptions& /*tls*/,
    const WebSocketHandler& /*handler*/,
    const WebSocketFilter& /*filter*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that DNS listening is unavailable.
 * @param endpoint Unused bind endpoint.
 * @param handler Unused DNS handler.
 * @return An unsupported listener result.
 */
ListenResult EventLoop::ListenDns(const Endpoint& /*endpoint*/, const DnsHandler& /*handler*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that SMTP listening is unavailable.
 * @param endpoint Unused bind address.
 * @param handler Unused delivery callback.
 * @param filter Unused recipient callback.
 * @return Unsupported listener result.
 */
ListenResult EventLoop::ListenSmtp(
    const Endpoint& /*endpoint*/,
    const MailHandler& /*handler*/,
    const RecipientFilter& /*filter*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that SMTPS listening is unavailable.
 * @param endpoint Unused bind address.
 * @param tls Unused credentials.
 * @param handler Unused delivery callback.
 * @param filter Unused recipient callback.
 * @return Unsupported listener result.
 */
ListenResult EventLoop::ListenSmtps(
    const Endpoint& /*endpoint*/,
    const TlsOptions& /*tls*/,
    const MailHandler& /*handler*/,
    const RecipientFilter& /*filter*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that NTP listening is unavailable.
 * @param endpoint Unused UDP endpoint.
 * @return Unsupported listener result.
 */
ListenResult EventLoop::ListenNtp(const Endpoint& /*endpoint*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that MQTT is unavailable on this target.
 * @param endpoint Unused endpoint.
 * @param auth Unused authentication callback.
 * @return Unsupported listener result.
 */
ListenResult EventLoop::ListenMqtt(
    const Endpoint& /*endpoint*/,
    const MqttAuthenticator& /*auth*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that Pop3 is unavailable on this target.
 * @param endpoint Unused endpoint.
 * @param handler Unused mailbox callback.
 * @return Unsupported listener result.
 */
ListenResult EventLoop::ListenPop3(
    const Endpoint& /*endpoint*/,
    const MailboxHandler& /*handler*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that Pop3s is unavailable on this target.
 * @param endpoint Unused endpoint.
 * @param tls Unused credentials.
 * @param handler Unused mailbox callback.
 * @return Unsupported listener result.
 */
ListenResult EventLoop::ListenPop3s(
    const Endpoint& /*endpoint*/,
    const TlsOptions& /*tls*/,
    const MailboxHandler& /*handler*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that Imap is unavailable on this target.
 * @param endpoint Unused endpoint.
 * @param handler Unused mailbox callback.
 * @return Unsupported listener result.
 */
ListenResult EventLoop::ListenImap(
    const Endpoint& /*endpoint*/,
    const MailboxHandler& /*handler*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that Imaps is unavailable on this target.
 * @param endpoint Unused endpoint.
 * @param tls Unused credentials.
 * @param handler Unused mailbox callback.
 * @return Unsupported listener result.
 */
ListenResult EventLoop::ListenImaps(
    const Endpoint& /*endpoint*/,
    const TlsOptions& /*tls*/,
    const MailboxHandler& /*handler*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that SSH listening is unavailable.
 * @param endpoint Unused endpoint.
 * @param identity Unused host identity.
 * @param auth Unused authentication callback.
 * @param command Unused command callback.
 * @return Unsupported listener result.
 */
ListenResult EventLoop::ListenSsh(
    const Endpoint& /*endpoint*/,
    const TlsOptions& /*identity*/,
    const SshAuthenticator& /*auth*/,
    const SshCommand& /*command*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that SFTP listening is unavailable.
 * @param endpoint Unused endpoint.
 * @param identity Unused host identity.
 * @param auth Unused authentication callback.
 * @param files Unused files.
 * @return Unsupported listener result.
 */
ListenResult EventLoop::ListenSftp(
    const Endpoint& /*endpoint*/,
    const TlsOptions& /*identity*/,
    const SshAuthenticator& /*auth*/,
    const SftpFiles& /*files*/) {
    return {0, 0, Unsupported()};
}

/**
 * @brief Report that the listener does not exist on this target.
 * @param listener Unused listener ID.
 * @return False.
 */
bool EventLoop::Close(std::uintptr_t /*listener*/) noexcept {
    return false;
}

/**
 * @brief Report that no WebSocket transport is available.
 * @param connection Unused session ID.
 * @param payload Unused message bytes.
 * @param binary Unused opcode selector.
 * @return Unsupported operation error.
 */
std::error_code EventLoop::SendWebSocket(
    std::uintptr_t /*connection*/,
    std::string_view /*payload*/,
    bool /*binary*/) {
    return Unsupported();
}

/**
 * @brief Report that the target does not provide an event queue.
 * @param timeout Unused wait duration.
 * @return Unsupported operation error.
 */
std::error_code EventLoop::Poll(std::chrono::milliseconds /*timeout*/) {
    return Unsupported();
}

/**
 * @brief Report that the target does not provide an event queue.
 * @return Unsupported operation error.
 */
std::error_code EventLoop::Run() {
    return Unsupported();
}

/**
 * @brief Report that no event loop is available.
 * @param handler Unused error callback.
 * @return Unsupported operation error.
 */
std::error_code EventLoop::SetErrorHandler(const ErrorHandler& /*handler*/) {
    return Unsupported();
}

/**
 * @brief Ignore a stop request for an inactive loop.
 */
void EventLoop::Stop() noexcept {
}

/**
 * @brief Report the absence of native inbound sockets.
 * @return False.
 */
bool EventLoop::IsSupported() const noexcept {
    return false;
}

/**
 * @brief Report protocol availability on a target without native sockets.
 * @param protocol Unused requested listener.
 * @return False for every listener.
 */
bool EventLoop::Supports(Protocol /*protocol*/) const noexcept {
    return false;
}

}  // namespace XOS::Service
