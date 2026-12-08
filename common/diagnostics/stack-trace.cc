/**
 * @file stack-trace.cc
 * @brief Captures stack addresses through available platform unwinders.
 */

#include "stack-trace.h"

#include <algorithm>
#include <array>

#if defined(_WIN32)
#include <windows.h>
#elif (defined(__APPLE__) || defined(__GLIBC__)) && __has_include(<execinfo.h>)
#define COMMON_USE_EXECINFO
#include <execinfo.h>
#elif defined(__linux__) && __has_include(<unwind.h>)
#define COMMON_USE_UNWIND_BACKTRACE
#include <unwind.h>
#endif

// Preserve the frame skipped by each capture function across optimization levels.
#if defined(_MSC_VER)
#define COMMON_STACK_TRACE_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define COMMON_STACK_TRACE_NOINLINE [[gnu::noinline]]
#else
#define COMMON_STACK_TRACE_NOINLINE
#endif

namespace XOS::Common {
namespace {

/**
 * @brief Maximum depth of the temporary array supplied to the native unwinder.
 */
constexpr std::size_t kMaxFrames = 128;

#ifdef COMMON_USE_UNWIND_BACKTRACE
/**
 * @brief Holds the caller's output and skip count during native unwinding.
 */
struct StackCapture {
    /**
     * @brief Writable range supplied by the caller.
     */
    std::span<std::uintptr_t> output_;
    /**
     * @brief Leading native frames to omit.
     */
    std::size_t to_skip_;
    /**
     * @brief Number of addresses already stored.
     */
    std::size_t written_;
};

/**
 * @brief Receive one frame from the C++ toolchain's unwinder.
 * @param context Native cursor for the current frame.
 * @param argument Borrowed frame capture state.
 * @return End-of-stack when the output is full or the cursor has ended.
 */
_Unwind_Reason_Code VisitFrame(_Unwind_Context* context, void* argument) noexcept {
    auto& capture = *static_cast<StackCapture*>(argument);
    if (capture.to_skip_ != 0) {
        --capture.to_skip_;
        return _URC_NO_REASON;
    }
    const auto address = _Unwind_GetIP(context);
    if (address == 0) {
        return _URC_END_OF_STACK;
    }
    capture.output_[capture.written_++] = address;
    return capture.written_ == capture.output_.size() ? _URC_END_OF_STACK : _URC_NO_REASON;
}
#endif

}  // namespace

/**
 * @brief Capture a bounded native backtrace and copy its raw addresses to the output.
 * @param output Caller-owned address storage.
 * @param skip Additional frames to omit.
 * @return Number of valid addresses stored.
 */
COMMON_STACK_TRACE_NOINLINE
std::size_t CaptureStackTrace(std::span<std::uintptr_t> output, std::size_t skip) noexcept {
    if (output.empty() || skip >= kMaxFrames - 1) {
        return 0;
    }

    const auto first     = skip + 1;
    const auto requested = std::min(output.size(), kMaxFrames - first);
#ifdef COMMON_USE_UNWIND_BACKTRACE
    StackCapture capture{output.first(requested), first, 0};
    _Unwind_Backtrace(VisitFrame, &capture);
    return capture.written_;
#elif defined(_WIN32) || defined(COMMON_USE_EXECINFO)
    // Keep native pointer storage bounded and omit the capture routine's own frame.
    std::array<void*, kMaxFrames> frames;
#if defined(_WIN32)
    const auto before   = std::size_t{0};
    const auto recorded = CaptureStackBackTrace(
        static_cast<DWORD>(first), static_cast<DWORD>(requested), frames.data(), nullptr);
#else
    const auto before   = first;
    const auto recorded = backtrace(frames.data(), static_cast<int>(first + requested));
#endif
    if (recorded <= 0 || static_cast<std::size_t>(recorded) <= before) {
        return 0;
    }
    const auto count = static_cast<std::size_t>(recorded) - before;
    for (std::size_t index = 0; index < count; ++index) {
        output[index] = reinterpret_cast<std::uintptr_t>(frames[before + index]);
    }
    return count;
#else
    static_cast<void>(requested);
    return 0;
#endif
}

/**
 * @brief Report backend availability before asking the unwinder to capture addresses.
 * @param output Caller-owned address buffer.
 * @param skip Additional frames to omit.
 * @return Frame count or operation_not_supported.
 */
COMMON_STACK_TRACE_NOINLINE
Result<std::size_t, std::errc> TryCaptureStackTrace(
    std::span<std::uintptr_t> output,
    std::size_t               skip) noexcept {
    using CaptureResult = Result<std::size_t, std::errc>;
#if defined(_WIN32) || defined(COMMON_USE_UNWIND_BACKTRACE) || defined(COMMON_USE_EXECINFO)
    // Omit the adapter as well as the native capture routine.
    return CaptureResult::Success(CaptureStackTrace(output, std::min(skip, kMaxFrames) + 1));
#else
    static_cast<void>(output);
    static_cast<void>(skip);
    return CaptureResult::Failure(std::errc::operation_not_supported);
#endif
}

}  // namespace XOS::Common

#undef COMMON_STACK_TRACE_NOINLINE
