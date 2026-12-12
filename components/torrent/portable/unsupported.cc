/**
 * @file unsupported.cc
 * @brief Keeps the public client usable without sockets, filesystem I/O, or worker threads.
 */

#include "../client.h"

#include <system_error>

namespace XOS::Torrent {

/**
 * @brief Completes the session type for unique_ptr destruction. No session is allocated.
 */
class Detail::Session {};

/**
 * @brief Leaves the client inactive without validating settings or opening a listener.
 * @param settings Ignored on this target.
 */
Client::Client(const Settings& settings) {
    static_cast<void>(settings);
}

/**
 * @brief Releases the inactive client.
 */
Client::~Client() = default;

/**
 * @brief Reports the absence of a listener.
 * @return Zero on all unsupported targets.
 */
std::uint16_t Client::ListenPort() const noexcept {
    return 0;
}

/**
 * @brief Reports the terminal download error without parsing the source.
 * @param source Unused path or magnet URI.
 * @param destination Unused output directory.
 * @param peers Unused peer list.
 * @return The failed transfer when exceptions are disabled.
 * @throws std::system_error The target has no native transport.
 */
Transfer Client::Download(
    std::string_view             source,
    const std::filesystem::path& destination,
    std::span<const Peer>        peers) {
    auto transfer = DownloadAsync(source, destination, peers);
    transfer.Wait();
    return transfer;
}

/**
 * @brief Returns an immediate failure without inspecting caller data.
 * @param source Unused path or magnet URI.
 * @param destination Unused output directory.
 * @param peers Unused peer list.
 * @return A terminal transfer.
 */
Transfer Client::DownloadAsync(
    [[maybe_unused]] std::string_view             source,
    [[maybe_unused]] const std::filesystem::path& destination,
    [[maybe_unused]] std::span<const Peer>        peers) {
    return Transfer({});
}

/**
 * @brief Reports the same terminal error for an owned source.
 * @param source Unused metadata source.
 * @param destination Unused output directory.
 * @param peers Unused peer list.
 * @return The failed transfer when exceptions are disabled.
 * @throws std::system_error The target has no native transport.
 */
Transfer Client::Download(
    const Source&                source,
    const std::filesystem::path& destination,
    std::span<const Peer>        peers) {
    auto transfer = DownloadAsync(source, destination, peers);
    transfer.Wait();
    return transfer;
}

/**
 * @brief Returns an immediate failure without copying or opening the source.
 * @param source Unused metadata source.
 * @param destination Unused output directory.
 * @param peers Unused peer list.
 * @return A terminal transfer.
 */
Transfer Client::DownloadAsync(
    [[maybe_unused]] const Source&                source,
    [[maybe_unused]] const std::filesystem::path& destination,
    [[maybe_unused]] std::span<const Peer>        peers) {
    return Transfer({});
}

/**
 * @brief Creates a stateless failure handle.
 * @param job Always empty because this backend has no workers.
 */
Transfer::Transfer([[maybe_unused]] std::shared_ptr<Detail::Job>&& job) {
}

/**
 * @brief Reports the backend error even after cancellation or client destruction.
 * @return A completed failure with no retries, peers, or output.
 */
Progress Transfer::GetProgress() const {
    Progress progress;
    progress.phase_      = Phase::FAILED;
    progress.error_      = "unsupported";
    progress.error_code_ = std::make_error_code(std::errc::operation_not_supported);
    return progress;
}

/**
 * @brief Reports the absence of downloaded files.
 * @return An empty path.
 */
std::filesystem::path Transfer::GetOutputPath() const {
    return {};
}

/**
 * @brief Reports the failure immediately, leaving it in the snapshot on exception-free targets.
 * @throws std::system_error The target has no native transport.
 */
void Transfer::Wait() const {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    throw std::system_error(
        std::make_error_code(std::errc::operation_not_supported), "unsupported");
#endif
}

/**
 * @brief Observes the same terminal failure as Wait without using a timer.
 * @param timeout Ignored because the result is already available.
 * @return False on exception-free targets.
 * @throws std::system_error The target has no native transport.
 */
bool Transfer::WaitFor([[maybe_unused]] std::chrono::milliseconds timeout) const {
    Wait();
    return false;
}

/**
 * @brief Preserves the terminal failure. No work is pending.
 */
void Transfer::Cancel() const {
}

}
