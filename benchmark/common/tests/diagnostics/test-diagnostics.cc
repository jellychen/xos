/**
 * @file test-diagnostics.cc
 * @brief Exercises Common's diagnostics contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/diagnostics/log.h"
#include "../../../../common/diagnostics/stack-trace.h"
#include "../../../../common/functional/scope-exit.h"
#include "../../../../common/thread/waitable-event.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>

#ifdef __ANDROID__
#include <unistd.h>
#endif

using namespace std::string_view_literals;

namespace XOS::Common::Tests {

namespace {

/**
 * @brief Count valid diagnostics routed through the test sink.
 */
std::atomic<unsigned> kMessages{0};

/**
 * @brief Receive a diagnostic and validate its call-site information.
 * @param level Diagnostic severity.
 * @param message Borrowed message.
 * @param location Originating source location.
 */
void CaptureDiagnostic(
    XOS::Common::LogLevel       level,
    std::string_view            message,
    XOS::Common::SourceLocation location) noexcept {
    CHECK(!std::string_view(location.file_name()).empty() && location.line() > 0);
    CHECK(!message.empty());
    CHECK(level == XOS::Common::LogLevel::INFO || level == XOS::Common::LogLevel::FAILURE);
    kMessages.fetch_add(1, std::memory_order_relaxed);
}

#if defined(_WIN32) || ((defined(__APPLE__) || defined(__unix__)) && !defined(__wasi__))
/**
 * @brief Keep the native stderr lock across a nested diagnostic as another thread logs.
 */
void CheckStderrContention() {
    using namespace std::chrono_literals;
    const auto      oldSink  = SetLogSink(nullptr);
    const auto      oldLevel = SetMinimumLogLevel(LogLevel::INFO);
    const ScopeExit restore([&]() noexcept {
        SetLogSink(oldSink);
        SetMinimumLogLevel(oldLevel);
    });

    WaitableEvent started(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent finished(WaitableEvent::ResetMode::MANUAL);
#ifdef _WIN32
    ::_lock_file(stderr);
#else
    ::flockfile(stderr);
#endif
    std::thread worker([&] {
        started.Signal();
        Log(LogLevel::INFO, "diagnostic from competing writer");
    });
    std::thread watchdog([&] {
        if (!finished.WaitUntil(Deadline::After(5s))) {
            // A lock-order regression may also block CHECK's own diagnostic.
            std::abort();
        }
    });
    started.Wait();
    // Let the second writer contend for the locked stream before writing on the owner.
    std::this_thread::sleep_for(25ms);
    Log(LogLevel::INFO, "diagnostic from stderr owner");
#ifdef _WIN32
    ::_unlock_file(stderr);
#else
    ::funlockfile(stderr);
#endif
    worker.join();
    finished.Signal();
    watchdog.join();
}
#endif

#ifdef __ANDROID__
/**
 * @brief Verify that native Android stderr redirection preserves binary log bytes.
 */
void CheckAndroidStderrRecord() {
    std::array<int, 2> descriptors{};
    CHECK(pipe(descriptors.data()) == 0);
    const ScopeExit closeRead([&]() noexcept { close(descriptors[0]); });
    const int saved = dup(STDERR_FILENO);
    CHECK(saved >= 0);
    {
        const ScopeExit restore([&]() noexcept {
            CHECK(dup2(saved, STDERR_FILENO) == STDERR_FILENO);
            close(saved);
            close(descriptors[1]);
        });
        CHECK(dup2(descriptors[1], STDERR_FILENO) == STDERR_FILENO);
        const auto sink = SetLogSink(nullptr);
        const auto level = SetMinimumLogLevel(LogLevel::INFO);
        Log(LogLevel::INFO, "before\0after"sv);
        SetMinimumLogLevel(level);
        SetLogSink(sink);
    }

    std::array<char, 8192> record;
    const auto size = read(descriptors[0], record.data(), record.size());
    CHECK(size > 0);
    const std::string_view message(record.data(), static_cast<std::size_t>(size));
    CHECK(message.starts_with("[INFO] ") && message.ends_with(" before\0after\n"sv));
}
#endif

}  // namespace

/**
 * @brief Verify check evaluation and test diagnostic sink replacement.
 */
void TestDiagnostics() {
    int evaluations = 0;
    CHECK(++evaluations == 1);
    DCHECK(++evaluations == 2);
#ifdef NDEBUG
    CHECK(evaluations == 1);
#else
    CHECK(evaluations == 2);
#endif
    const int before = evaluations;
    CHECK_EQ(++evaluations, before + 1);
    CHECK_NE(evaluations, 0);
    const auto level    = XOS::Common::SetMinimumLogLevel(XOS::Common::LogLevel::INFO);
    const auto previous = XOS::Common::SetLogSink(CaptureDiagnostic);
    CHECK(!XOS::Common::IsLogEnabled(XOS::Common::LogLevel::DEBUG));
    XOS::Common::Log(XOS::Common::LogLevel::DEBUG, "filtered"sv);
    XOS::Common::Log(XOS::Common::LogLevel::INFO, "message"sv);
    XOS::Common::Log(XOS::Common::LogLevel::FAILURE, "other"sv);
    CHECK(XOS::Common::SetLogSink(previous) == &CaptureDiagnostic);
    CHECK(kMessages.load(std::memory_order_relaxed) == 2);
    CHECK(XOS::Common::SetMinimumLogLevel(level) == XOS::Common::LogLevel::INFO);
#if defined(_WIN32) || ((defined(__APPLE__) || defined(__unix__)) && !defined(__wasi__))
    CheckStderrContention();
#endif
#ifdef __ANDROID__
    CheckAndroidStderrRecord();
#endif

    std::array<std::uintptr_t, 8> frames{};
    const auto                    count = XOS::Common::CaptureStackTrace(frames);
    CHECK(count <= frames.size() && (count == 0 || frames.front() != 0));
    CHECK(XOS::Common::CaptureStackTrace(frames, 128) == 0);
    const auto native = XOS::Common::TryCaptureStackTrace(frames);
#if defined(_WIN32) || ((defined(__APPLE__) || defined(__GLIBC__)) && __has_include(<execinfo.h>)) || \
    (defined(__linux__) && __has_include(<unwind.h>))
    CHECK(count != 0 && native && native.GetValue() != 0 && native.GetValue() <= frames.size());
    std::array<std::uintptr_t, 2> bounded{0, 1};
    const auto one = XOS::Common::TryCaptureStackTrace(std::span(bounded).first(1));
    CHECK(one && one.GetValue() == 1 && bounded[0] != 0 && bounded[1] == 1);
    const auto empty = XOS::Common::TryCaptureStackTrace(std::span<std::uintptr_t>{});
    CHECK(empty && empty.GetValue() == 0);
#else
    CHECK(!native && native.GetError() == std::errc::operation_not_supported);
#endif
}

}  // namespace XOS::Common::Tests
