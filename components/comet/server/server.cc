/**
 * @file server.cc
 * @brief Forwards thread-safe listener, session, credential and push operations to the worker.
 */

#include "server.h"
#include "server-group.h"

namespace XOS::Comet {
namespace {

/**
 * @brief Borrow byte-span storage as wire bytes.
 * @param bytes Binary payload.
 * @return Borrowed byte view, including a valid empty view.
 */
std::string_view Bytes(std::span<const std::byte> bytes) noexcept {
    return bytes.empty()
               ? std::string_view{}
               : std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

}  // namespace

/**
 * @brief Configure a listener worker.
 * @param options Listener settings.
 * @param events Observer.
 * @param authenticate Optional session validator.
 */
Server::Server(
    const ServerOptions& options,
    const EventHandler&  events,
    const Authenticator& authenticate)
    : group_(Detail::ServerGroup::Create(options, events, authenticate)) {
}

/**
 * @brief Stop and drain the server worker.
 */
Server::~Server() {
    group_->Join();
}

/**
 * @brief Start the listener worker.
 * @return Immediate worker status.
 */
std::error_code Server::Start() {
    return group_->Start();
}

/**
 * @brief Request asynchronous server shutdown.
 */
void Server::Stop() noexcept {
    group_->Stop();
}

/**
 * @brief Query the endpoint lifecycle.
 * @return Atomic worker state.
 */
State Server::GetState() const noexcept {
    return group_->GetState();
}

/**
 * @brief Query the authenticated session count.
 * @return Atomic online snapshot.
 */
std::size_t Server::GetOnlineCount() const noexcept {
    return group_->OnlineCount();
}

/**
 * @brief Insert or renew a credential.
 * @param passphrase Exact token.
 * @param ttl Lifetime.
 * @return Validation or update status.
 */
std::error_code Server::SetPassphrase(std::string_view passphrase, std::chrono::milliseconds ttl) {
    return group_->SetPassphrase(passphrase, ttl);
}

/**
 * @brief Remove one credential.
 * @param passphrase Exact token.
 * @return Whether it was removed.
 */
bool Server::RemovePassphrase(std::string_view passphrase) noexcept {
    return group_->RemovePassphrase(passphrase);
}

/**
 * @brief Queue a targeted text push.
 * @param sessionId Target.
 * @param text Content.
 * @param compression Encoding.
 * @param completion Admission callback.
 * @return Posting status.
 */
std::error_code Server::PushText(
    std::string_view   sessionId,
    std::string_view   text,
    Compression        compression,
    const PushHandler& completion) {
    return sessionId.empty()
               ? std::make_error_code(std::errc::invalid_argument)
               : group_->Push(sessionId, text, Detail::Command::TEXT, compression, completion);
}

/**
 * @brief Queue a targeted binary push.
 * @param sessionId Target.
 * @param data Content.
 * @param compression Encoding.
 * @param completion Admission callback.
 * @return Posting status.
 */
std::error_code Server::PushBinary(
    std::string_view           sessionId,
    std::span<const std::byte> data,
    Compression                compression,
    const PushHandler&         completion) {
    return sessionId.empty()
               ? std::make_error_code(std::errc::invalid_argument)
               : group_->Push(
                     sessionId, Bytes(data), Detail::Command::BINARY, compression, completion);
}

/**
 * @brief Queue a text broadcast.
 * @param text Content.
 * @param compression Encoding.
 * @param completion Admission callback.
 * @return Posting status.
 */
std::error_code Server::BroadcastText(
    std::string_view   text,
    Compression        compression,
    const PushHandler& completion) {
    return group_->Push({}, text, Detail::Command::TEXT, compression, completion);
}

/**
 * @brief Queue a binary broadcast.
 * @param data Content.
 * @param compression Encoding.
 * @param completion Admission callback.
 * @return Posting status.
 */
std::error_code Server::BroadcastBinary(
    std::span<const std::byte> data,
    Compression                compression,
    const PushHandler&         completion) {
    return group_->Push({}, Bytes(data), Detail::Command::BINARY, compression, completion);
}

}  // namespace XOS::Comet
