#ifndef NXR_NET_TEST_HTTP_DOWNLOAD_TEST_H
#define NXR_NET_TEST_HTTP_DOWNLOAD_TEST_H

#include "async-callback-test.h"
#include "../../../components/net/protocol/http/downloader.h"
#include <common/diagnostics/source-location.h>
#include <common/files/temporary-directory.h>
#include <common/functional/scope-exit.h>

#include <array>
#include <fstream>
#include <iterator>
#include <thread>

namespace Net::TestSupport {

using namespace std::chrono_literals;

/**
 * @brief Fail a regression test when its assertion is false.
 * @param condition Condition under test.
 * @param message Diagnostic used on failure.
 * @throws std::runtime_error If the condition is false.
 */
inline void Expect(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

/**
 * @brief Check that an operation throws the requested Net error kind.
 * @param operation Action under test.
 * @param kind Expected category.
 * @param location Source line of the check, used in failure diagnostics.
 */
template <typename Operation>
void ExpectError(
    Operation            operation,
    ErrorKind            kind,
    XOS::Common::SourceLocation location = XOS::Common::SourceLocation::current()) {
    try {
        operation();
    } catch (const Error& error) {
        Expect(error.Kind() == kind, error.what());
        return;
    }
    throw std::runtime_error("Expected a Net::Error at line " + std::to_string(location.line()));
}

/**
 * @brief Wait a bounded time for a test operation and retrieve its result.
 * @param result Future to inspect.
 * @param description Diagnostic for an operation that stalls.
 * @return Operation result.
 */
template <typename Value>
Value Take(std::future<Value>& result, std::string_view description) {
    Expect(result.wait_for(2s) == std::future_status::ready, description);
    return result.get();
}

/** @brief Check that concurrent publications and failures on one destination keep complete data. */
inline void TestConcurrentDownloads(
    const ClientOptions& options, const std::filesystem::path& destination) {
    HttpDownloader downloader(options);
    std::array<std::future<void>, 6> producers;
    for (std::size_t index = 0; index < producers.size(); ++index) {
        producers[index] = std::async(std::launch::async, [&, index] {
            const auto url = index % 2 ? "/download-pattern-a" : "/download-pattern-b";
            for (int round = 0; round < 3; ++round) {
                if (round == 1) {
                    auto failed = downloader.DownloadToFileAsync(
                        url, destination, {.max_response_body_bytes_ = 100 * 1024});
                    ExpectError([&] { Take(failed, "simultaneous failure stalled"); },
                                ErrorKind::RESPONSE_TOO_LARGE);
                } else {
                    auto complete = downloader.DownloadToFileAsync(url, destination);
                    Take(complete, "simultaneous download stalled");
                }
            }
        });
    }
    for (auto& producer : producers) {
        producer.get();
    }
    std::ifstream file(destination, std::ios::binary);
    const std::string bytes(std::istreambuf_iterator<char>(file), {});
    Expect(bytes.size() == 256 * 1024 &&
               (bytes == std::string(bytes.size(), 'a') || bytes == std::string(bytes.size(), 'b')),
           "simultaneous downloads changed or truncated the published file");
}

/** @brief Check streamed binary data and atomic publication through the public downloader. */
inline void TestHttpDownloads(const ClientOptions& options, bool testLargeFile = false) {
    auto directory = XOS::Common::TemporaryDirectory::Create();
    Expect(static_cast<bool>(directory), "could not create HTTP download test directory");
    const auto& root = directory.GetValue().Path();
#ifdef _WIN32
    const auto destination = root / L"\u4e0b\u8f7d data.bin";
#else
    const auto destination = root / "data.bin";
#endif
    const std::string_view binary("\0net\xff\r\n", 7);
    auto serial = options;
    serial.max_concurrent_requests_ = 1;
    serial.max_pending_operations_ = 1;
    HttpDownloader downloader(serial);
    Expect(CallbackResult<Response>([&](auto callback) {
               return downloader.DownloadToMemoryWithCallback("/download-binary", std::move(callback));
           }).body_ == binary, "Memory download callback changed binary data");
    CallbackResult<void>([&](auto callback) {
        return downloader.DownloadToFileWithCallback("/download-binary", destination, std::move(callback));
    });
    CallbackError<Response>([&](auto callback) {
        return downloader.DownloadToMemoryWithCallback("/missing", std::move(callback));
    }, ErrorKind::HTTP);
    const auto readFile = [](const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        Expect(static_cast<bool>(file), "download destination could not be opened");
        return std::string(std::istreambuf_iterator<char>(file), {});
    };
    const auto entryCount = [&] {
        return std::distance(
            std::filesystem::directory_iterator(root), std::filesystem::directory_iterator{});
    };
    auto memory = downloader.DownloadToMemoryAsync("/download-binary");
    const auto response = Take(memory, "memory download stalled");
    Expect(response.status_ == 200 && response.body_ == binary, "memory download changed binary data");
    auto initial = downloader.DownloadToFileAsync("/download-redirect", destination);
    Take(initial, "redirected file download stalled");
    Expect(readFile(destination) == binary && entryCount() == 1,
           "invalid file after download or staging leaked");

    const RequestOptions blocking{.timeout_ = 2s};
    const auto blockingResponse = downloader.DownloadToMemory("/download-binary", blocking);
    Expect(blockingResponse.status_ == 200 && blockingResponse.body_ == binary,
           "blocking memory download changed binary data");
    downloader.DownloadToFile("/download-binary", destination, blocking);
    Expect(readFile(destination) == binary && entryCount() == 1,
           "blocking file download changed binary data or leaked staging");
    const RequestOptions shortDeadline{.timeout_ = 250ms};
    ExpectError([&] { static_cast<void>(downloader.DownloadToMemory("/fault-stall", shortDeadline)); },
                ErrorKind::TIMEOUT);
    ExpectError([&] { downloader.DownloadToFile("/fault-stall", destination, shortDeadline); },
                ErrorKind::TIMEOUT);
    Expect(readFile(destination) == binary && entryCount() == 1,
           "blocking timeout changed destination or leaked staging");

    auto missing = downloader.DownloadToMemoryAsync("/missing", {.throw_on_http_error_ = false});
    ExpectError([&] { Take(missing, "missing memory download stalled"); }, ErrorKind::HTTP);
    const auto checkFailure = [&](std::string_view url, ErrorKind kind, RequestOptions request = {}) {
        auto failed = downloader.DownloadToFileAsync(url, destination, std::move(request));
        ExpectError([&] { Take(failed, "failed file download stalled"); }, kind);
        Expect(readFile(destination) == binary && entryCount() == 1,
               "failed download changed destination or leaked staging");
    };
    checkFailure("/missing", ErrorKind::HTTP);
    checkFailure("/download-partial", ErrorKind::HTTP);
    checkFailure("/fault-reset", ErrorKind::TRANSPORT);
    checkFailure("/fault-chunk", ErrorKind::TRANSPORT);
    checkFailure("/fault-stall", ErrorKind::TIMEOUT, {.timeout_ = 250ms});
    checkFailure("/compressed-large", ErrorKind::RESPONSE_TOO_LARGE,
                 {.max_response_body_bytes_ = 1024});

    Net::StopSource stop;
    auto active = downloader.DownloadToFileAsync(
        "/download-hold", destination, {.timeout_ = 10s, .stop_token_ = stop.get_token()});
    const auto until = std::chrono::steady_clock::now() + 2s;
    while (entryCount() == 1 && std::chrono::steady_clock::now() < until) {
        std::this_thread::sleep_for(5ms);
    }
    Expect(entryCount() == 2 && readFile(destination) == binary,
           "downloader exposed a partial destination");
    Net::StopSource queuedStop;
    auto queued = downloader.DownloadToMemoryAsync(
        "/download-binary", {.stop_token_ = queuedStop.get_token()});
    auto overflow = downloader.DownloadToMemoryAsync("/download-binary");
    ExpectError([&] { Take(overflow, "full download queue stalled"); }, ErrorKind::BACKPRESSURE);
    queuedStop.request_stop();
    ExpectError([&] { Take(queued, "queued cancellation stalled"); }, ErrorKind::CANCELLED);
    auto timedOut = downloader.DownloadToMemoryAsync("/download-binary", {.timeout_ = 100ms});
    ExpectError([&] { Take(timedOut, "queued deadline stalled"); }, ErrorKind::TIMEOUT);
    const auto decoded = root / "decoded.bin";
    auto relative = [&] {
        auto original = std::filesystem::current_path();
        const XOS::Common::ScopeExit restore([&]() noexcept {
            std::error_code error;
            std::filesystem::current_path(original, error);
        });
        std::filesystem::current_path(root);
        return downloader.DownloadToFileAsync("/compressed", decoded.filename());
    }();
    stop.request_stop();
    ExpectError([&] { Take(active, "cancelled file download stalled"); }, ErrorKind::CANCELLED);
    Take(relative, "queued relative file download stalled");
    Expect(readFile(decoded) == "compressed response" && entryCount() == 2,
           "relative download used the wrong working directory or leaked staging");
    std::filesystem::remove(decoded);
    Expect(readFile(destination) == binary, "cancelled download changed the destination");
    checkFailure("/download-binary", ErrorKind::CANCELLED, {.stop_token_ = stop.get_token()});

    auto noParent = downloader.DownloadToFileAsync("/download-binary", root / "absent" / "data");
    try {
        Take(noParent, "missing-parent download stalled");
        throw std::runtime_error("download unexpectedly created the missing parent directory");
    } catch (const Error& error) {
        Expect(error.Kind() == ErrorKind::FILE_STORAGE &&
                   error.SystemCode() == std::errc::no_such_file_or_directory &&
                   error.CurlCode() == 0 && !error.Status(),
               "missing-parent download lost the underlying filesystem error");
    }
    const auto existingDirectory = root / "existing";
    std::filesystem::create_directory(existingDirectory);
    auto directoryTarget = downloader.DownloadToFileAsync("/download-binary", existingDirectory);
    ExpectError([&] { Take(directoryTarget, "directory-target download stalled"); }, ErrorKind::FILE_STORAGE);
    Expect(std::filesystem::is_directory(existingDirectory) && entryCount() == 2,
           "rename failure changed the destination directory or leaked staging");

    auto empty = downloader.DownloadToFileAsync(
        "/download-empty", destination, {.max_response_body_bytes_ = 0});
    Take(empty, "empty download stalled");
    Expect(readFile(destination).empty(), "empty download did not replace the destination");

    TestConcurrentDownloads(options, destination);
    Expect(entryCount() == 2, "simultaneous downloads leaked staging files");

    if (testLargeFile) {
        // This file is larger than the shared HTTP response buffer limit.
        constexpr std::size_t size = 129 * 1024 * 1024;
        auto large = downloader.DownloadToFileAsync(
            "/download-large", destination, {.timeout_ = 20s, .max_response_body_bytes_ = size});
        large.get();
        Expect(std::filesystem::file_size(destination) == size && entryCount() == 2,
               "large file download was incomplete or leaked staging");
        std::ifstream file(destination, std::ios::binary);
        std::array<char, 64 * 1024> expected;
        std::array<char, expected.size()> actual;
        expected.fill(static_cast<char>(0xa5));
        for (std::size_t offset = 0; offset < size; offset += actual.size()) {
            Expect(static_cast<bool>(file.read(actual.data(), actual.size())) && actual == expected,
                   "large file download changed bytes");
        }
    }
}

}  // namespace Net::TestSupport

#endif  // NXR_NET_TEST_HTTP_DOWNLOAD_TEST_H
