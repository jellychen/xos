/**
 * @file test-diagnostics.cc
 * @brief Exercises Common's diagnostics contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/diagnostics/log.h"
#include "../../../../common/diagnostics/stack-trace.h"

#include <array>
#include <atomic>
#include <string_view>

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
    std::string_view       message,
    XOS::Common::SourceLocation location) noexcept {
    CHECK(!std::string_view(location.file_name()).empty() && location.line() > 0);
    CHECK(!message.empty());
    CHECK(level == XOS::Common::LogLevel::INFO || level == XOS::Common::LogLevel::FAILURE);
    kMessages.fetch_add(1, std::memory_order_relaxed);
}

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

    std::array<std::uintptr_t, 8> frames{};
    const auto                    count = XOS::Common::CaptureStackTrace(frames);
    CHECK(count <= frames.size() && (count == 0 || frames.front() != 0));
    CHECK(XOS::Common::CaptureStackTrace(frames, 128) == 0);
    const auto native = XOS::Common::TryCaptureStackTrace(frames);
#if defined(_WIN32) || ((defined(__APPLE__) || defined(__GLIBC__)) && __has_include(<execinfo.h>)) || \
    (defined(__linux__) && __has_include(<unwind.h>))
    CHECK(count != 0 && native && native.GetValue() != 0 && native.GetValue() <= frames.size());
    std::array<std::uintptr_t, 2> bounded{0, 1};
    const auto                    one = XOS::Common::TryCaptureStackTrace(std::span(bounded).first(1));
    CHECK(one && one.GetValue() == 1 && bounded[0] != 0 && bounded[1] == 1);
    const auto empty = XOS::Common::TryCaptureStackTrace(std::span<std::uintptr_t>{});
    CHECK(empty && empty.GetValue() == 0);
#else
    CHECK(!native && native.GetError() == std::errc::operation_not_supported);
#endif
}

}  // namespace XOS::Common::Tests
