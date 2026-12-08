/**
 * @file log.cc
 * @brief Routes diagnostics to an installed callback or serialized stderr output.
 */

#include "log.h"
#include "check.h"
#include "../functional/scope-exit.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>

#ifdef __ANDROID__
#include <array>
#include <cerrno>
#include <charconv>
#include <span>
#include <sys/uio.h>
#include <unistd.h>
#endif

namespace XOS::Common {
namespace {

/**
 * @brief Process-wide sink published across logging threads.
 */
constinit std::atomic<LogSink> kSink{nullptr};

/**
 * @brief Minimum severity consulted before requesting the configured sink.
 */
constinit std::atomic<LogLevel> kMinimumLevel{LogLevel::DEBUG};

/**
 * @brief Tracks sink invocation to route recursive diagnostics to stderr.
 */
thread_local bool kInsideSink = false;

/**
 * @brief Obtain a short stderr severity label.
 * @param level Severity of the message.
 * @return Static string for the level.
 */
const char* LevelName(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::DEBUG:   return "DEBUG";
    case LogLevel::INFO:    return "INFO";
    case LogLevel::WARNING: return "WARNING";
    case LogLevel::FAILURE: return "ERROR";
    case LogLevel::FATAL:   return "FATAL";
    }
    return "UNKNOWN";
}

#ifdef __ANDROID__
/**
 * @brief Write the entire stderr record without acquiring Bionic's FILE lock.
 * @param parts Borrowed pieces of one diagnostic, in output order.
 * @details Android 5.0's standard streams have nonrecursive FILE locks. Using the
 *          descriptor keeps the log callable from inside a caller's stderr transaction.
 */
void WriteAndroidStderr(std::span<const std::string_view, 10> parts) noexcept {
    std::array<iovec, 10> buffers;
    for (std::size_t index = 0; index < parts.size(); ++index) {
        buffers[index] = {const_cast<char*>(parts[index].data()), parts[index].size()};
    }

    // Only raw descriptor operations run under this lock, so there is no FILE lock inversion.
    static constinit std::mutex outputMutex;
    const std::lock_guard       lock(outputMutex);
    std::span<iovec>            pending = buffers;
    while (!pending.empty()) {
        const auto written =
            ::writev(STDERR_FILENO, pending.data(), static_cast<int>(pending.size()));
        if (written < 0 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            return;
        }

        auto consumed = static_cast<std::size_t>(written);
        // Resume at the first unwritten byte if the descriptor accepted only a prefix.
        while (!pending.empty() && consumed >= pending.front().iov_len) {
            consumed -= pending.front().iov_len;
            pending = pending.subspan(1);
        }
        if (consumed != 0) {
            auto& first    = pending.front();
            first.iov_base = static_cast<char*>(first.iov_base) + consumed;
            first.iov_len -= consumed;
        }
    }
}
#endif

/**
 * @brief Write one complete diagnostic through the built-in sink.
 * @param level Severity of the diagnostic.
 * @param prefix Optional string placed immediately before the message body.
 * @param message Bytes to write, including any embedded NUL bytes.
 * @param location Originating source file and line.
 */
void WriteStderr(
    LogLevel         level,
    const char*      prefix,
    std::string_view message,
    SourceLocation   location) noexcept {
#if defined(__ANDROID__)
    // Every supported SourceLocation line number fits in 24 decimal bytes.
    std::array<char, 24> line;
    const auto length = std::to_chars(line.data(), line.data() + line.size(), location.line());
    const std::array<std::string_view, 10> parts{
        "[",
        LevelName(level),
        "] ",
        location.file_name(),
        ":",
        std::string_view(line.data(), static_cast<std::size_t>(length.ptr - line.data())),
        " ",
        prefix,
        message,
        "\n",
    };
    WriteAndroidStderr(parts);
#else
    // Serialize the whole record using the CRT's stream lock. A second mutex would
    // invert lock ordering when a caller logs inside its own stderr transaction.
#if defined(_WIN32)
    ::_lock_file(stderr);
    const ScopeExit unlock([]() noexcept { ::_unlock_file(stderr); });
#elif (defined(__APPLE__) || defined(__unix__)) && !defined(__wasi__)
    ::flockfile(stderr);
    const ScopeExit unlock([]() noexcept { ::funlockfile(stderr); });
#else
    static constinit std::mutex outputMutex;
    const std::lock_guard       lock(outputMutex);
#endif
    std::fprintf(
        stderr,
        "[%s] %s:%lu %s",
        LevelName(level),
        location.file_name(),
        static_cast<unsigned long>(location.line()),
        prefix);
    // fwrite preserves the complete view, and an empty view may hold a null pointer.
    if (!message.empty()) {
        std::fwrite(message.data(), 1, message.size(), stderr);
    }
    std::fputc('\n', stderr);
    std::fflush(stderr);
#endif
}

}  // namespace

/**
 * @brief Publish the new callback and retrieve the previous one.
 * @param sink Callback pointer or nullptr for the built-in sink.
 * @return Previous callback pointer.
 */
LogSink SetLogSink(LogSink sink) noexcept {
    return kSink.exchange(sink, std::memory_order_acq_rel);
}

/**
 * @brief Atomically replace the severity threshold.
 * @param level New minimum severity.
 * @return Previous minimum severity.
 */
LogLevel SetMinimumLogLevel(LogLevel level) noexcept {
    return kMinimumLevel.exchange(level, std::memory_order_relaxed);
}

/**
 * @brief Check the active threshold without consulting sink state.
 * @param level Severity to test.
 * @return True when this level is currently eligible.
 */
bool IsLogEnabled(LogLevel level) noexcept {
    return level == LogLevel::FATAL || level >= kMinimumLevel.load(std::memory_order_relaxed);
}

/**
 * @brief Forward a message, bypassing an active callback during recursive logging.
 * @param level Severity of the diagnostic.
 * @param message Borrowed diagnostic payload.
 * @param location Originating source file and line.
 */
void Log(LogLevel level, std::string_view message, SourceLocation location) noexcept {
    if (!IsLogEnabled(level)) {
        return;
    }
    // Read the selected callback once so each message uses a single sink.
    const auto sink = kSink.load(std::memory_order_acquire);
    if (sink && !kInsideSink) {
        kInsideSink = true;
        sink(level, message, location);
        kInsideSink = false;
        return;
    }
    WriteStderr(level, "", message, location);
}

/**
 * @brief Report the failed condition using stderr before aborting.
 * @param condition Expression text from the check macro.
 * @param location Originating source file and line.
 */
[[noreturn]] void Detail::CheckFailed(const char* condition, SourceLocation location) noexcept {
    WriteStderr(LogLevel::FATAL, "Check failed: ", condition, location);
    std::abort();
}

}  // namespace XOS::Common
