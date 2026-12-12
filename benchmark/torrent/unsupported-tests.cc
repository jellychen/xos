/**
 * @file unsupported-tests.cc
 * @brief Checks both public download paths without native sockets, threads, or filesystem I/O.
 */

#include <torrent/torrent.h>

#include <chrono>
#include <system_error>

namespace {

using namespace XOS::Torrent;

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
/**
 * @brief Checks the exception contract on builds that can propagate an error through Wait.
 * @param operation A synchronous download or wait.
 * @return True for the expected portable error.
 */
template <typename Operation>
bool ReportsUnsupported(Operation operation) {
    try {
        static_cast<void>(operation());
    } catch (const std::system_error& error) {
        return error.code() == std::errc::operation_not_supported;
    }
    return false;
}
#endif

/**
 * @brief Checks that cancellation and waiting preserve an immediate terminal failure.
 * @param task An inactive transfer, possibly detached from its client.
 * @return True if the result is observable without a worker.
 */
bool IsUnsupported(const Transfer& task) {
    /*
     * Cancel must not change a pre-existing failure into operation_canceled.
     */
    if (!task.GetProgress().IsDone()) {
        return false;
    }
    task.Cancel();
    const auto result = task.GetProgress();
    if (!result.IsDone() || result.phase_ != Phase::FAILED || result.Percent() != 0.0 ||
        result.error_code_ != std::errc::operation_not_supported ||
        result.error_ != "unsupported" || !result.output_path_.empty() ||
        !task.GetOutputPath().empty() || result.retries_ != 0) {
        return false;
    }

    /*
     * A terminal result should never consume this timeout.
     */
    constexpr auto kTimeout = std::chrono::hours(1);
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    return ReportsUnsupported([&] { task.Wait(); }) &&
           ReportsUnsupported([&] { return task.WaitFor(kTimeout); });
#else
    task.Wait();
    return !task.WaitFor(kTimeout);
#endif
}

}

/**
 * @brief Tests the umbrella header and both source types on a target with no backend.
 * @return Zero if probing and every public call agree.
 */
int main() {
    if (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED) {
        return 1;
    }

    /*
     * Verify that the result outlives the client without retaining a session.
     */
    const auto detached = Client().DownloadAsync("missing.torrent");
    if (!IsUnsupported(detached)) {
        return 2;
    }

    /*
     * Exercise typed sources and the text convenience API on one inactive client.
     */
    Client     client;
    const auto magnet = Source::FromMagnet("magnet:");
    if (client.ListenPort() != 0 || !IsUnsupported(client.DownloadAsync(magnet, "unused"))) {
        return 3;
    }
    const auto file = Source::FromFile("missing.torrent");
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    const bool textFailed = ReportsUnsupported([&] { return client.Download(""); });
    const bool fileFailed = ReportsUnsupported([&] { return client.Download(file, "unused"); });
#else
    const bool textFailed = IsUnsupported(client.Download(""));
    const bool fileFailed = IsUnsupported(client.Download(file, "unused"));
#endif
    return textFailed && fileFailed ? 0 : 4;
}
