/**
 * @file log.cc
 * @brief Routes diagnostics to an installed callback or serialized stderr output.
 */

#include "log.h"
#include "check.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>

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
 * @brief Synchronizes fallback writes so complete diagnostics stay together.
 */
constinit std::mutex kOutputMutex;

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
    const std::lock_guard lock(kOutputMutex);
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
