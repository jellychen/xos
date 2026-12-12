/**
 * @file unsupported.cc
 * @brief Keeps the full API inert when the native transports or their dependencies are unavailable.
 */

#include "../../comet.h"

namespace XOS::Comet {
namespace {

/**
 * @brief Report unavailable network operations.
 * @return Platform error.
 */
std::error_code Unsupported() noexcept {
    return std::make_error_code(std::errc::operation_not_supported);
}

}  // namespace

/**
 * @brief Create an inert endpoint.
 * @param options Unused client options.
 * @param events Observer.
 */
Client::Client(const ClientOptions&, const EventHandler&) {
}

/**
 * @brief Release an inert endpoint.
 */
Client::~Client() = default;

/**
 * @brief Report unavailable client transport.
 * @return Platform error.
 */
std::error_code Client::Start() {
    return Unsupported();
}

/**
 * @brief Stop an inert endpoint.
 */
void Client::Stop() noexcept {
}

/**
 * @brief Query the inert lifecycle.
 * @return IDLE.
 */
State Client::GetState() const noexcept {
    return State::IDLE;
}

/**
 * @brief Report an unavailable probe.
 * @return Platform error.
 */
std::error_code Client::SendHello() {
    return Unsupported();
}

/**
 * @brief Create an inert listener.
 * @param options Unused listener options.
 * @param events Observer.
 * @param authenticate Optional validator.
 */
Server::Server(const ServerOptions&, const EventHandler&, const Authenticator&) {
}

/**
 * @brief Release an inert listener.
 */
Server::~Server() = default;

/**
 * @brief Report unavailable listener transport.
 * @return Platform error.
 */
std::error_code Server::Start() {
    return Unsupported();
}

/**
 * @brief Stop an inert listener.
 */
void Server::Stop() noexcept {
}

/**
 * @brief Query the inert lifecycle.
 * @return IDLE.
 */
State Server::GetState() const noexcept {
    return State::IDLE;
}

/**
 * @brief Query the inert listener.
 * @return Zero.
 */
std::size_t Server::GetOnlineCount() const noexcept {
    return 0;
}

/**
 * @brief Report unavailable registry.
 * @param passphrase Unused token.
 * @param ttl Lifetime.
 * @return Platform error.
 */
std::error_code Server::SetPassphrase(std::string_view, std::chrono::milliseconds) {
    return Unsupported();
}

/**
 * @brief Query revocation.
 * @param passphrase Unused token.
 * @return False.
 */
bool Server::RemovePassphrase(std::string_view) noexcept {
    return false;
}

/**
 * @brief Report unavailable unicast.
 * @param sessionId Target.
 * @param text Content.
 * @param compression Encoding.
 * @param completion Callback.
 * @return Platform error.
 */
std::error_code
Server::PushText(std::string_view, std::string_view, Compression, const PushHandler&) {
    return Unsupported();
}

/**
 * @brief Report unavailable unicast.
 * @param sessionId Target.
 * @param data Content.
 * @param compression Encoding.
 * @param completion Callback.
 * @return Platform error.
 */
std::error_code
Server::PushBinary(std::string_view, std::span<const std::byte>, Compression, const PushHandler&) {
    return Unsupported();
}

/**
 * @brief Report unavailable broadcast.
 * @param text Content.
 * @param compression Encoding.
 * @param completion Callback.
 * @return Platform error.
 */
std::error_code Server::BroadcastText(std::string_view, Compression, const PushHandler&) {
    return Unsupported();
}

/**
 * @brief Report unavailable broadcast.
 * @param data Content.
 * @param compression Encoding.
 * @param completion Callback.
 * @return Platform error.
 */
std::error_code
Server::BroadcastBinary(std::span<const std::byte>, Compression, const PushHandler&) {
    return Unsupported();
}

}  // namespace XOS::Comet
