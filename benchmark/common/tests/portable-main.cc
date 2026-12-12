/**
 * @file portable-main.cc
 * @brief Exercises the installed Common subset without assuming native threads or processes.
 */

#include "common/files/util.h"
#include "common/numerics/secure-random.h"
#include "common/path/path.h"
#include "common/process/process.h"
#include "common/strings/ascii.h"
#include "common/strings/utf8.h"
#include "common/time/date.h"
#include "common/timer/timer.h"
#include "common/uuid/uuid.h"

#ifndef __wasi__
#include "common/json/codec.h"
#endif

#include <algorithm>
#include <array>
#include <cstdio>

namespace {

/**
 * @brief Monotonic test clock in milliseconds, advanced only by the test.
 */
std::uint64_t tick = 0;

/**
 * @brief Exercise dispatch, reentrant submission and cancellation without sleeping.
 * @param backend Heap or timing wheel implementation.
 * @return True only when the callbacks run exactly once at their deadlines.
 */
bool TestTimer(XOS::Common::Timer::Backend backend) {
    using XOS::Common::Timer;
    tick = 0;
    Timer timer(backend, []() noexcept { return tick; });
    int calls = 0;
    const auto canceled = timer.SetTimeout([&] { ++calls; }, 1);
    if (!timer.Cancel(canceled) || timer.Cancel(canceled)) {
        return false;
    }
    Timer::Handle next;
    const auto first = timer.SetTimeout(
        [&] {
            ++calls;
            next = timer.SetTimeout([&] { ++calls; }, 2);
        },
        5);
    if (!timer.IsValid(first) || timer.Tick() != 0) {
        return false;
    }
    tick = 5;
    if (timer.Tick() != 1 || calls != 1 || timer.IsValid(first) || !timer.IsValid(next)) {
        return false;
    }
    tick = 7;
    return timer.Tick() == 1 && calls == 2 && !timer.IsValid(next);
}

}  // namespace

/**
 * @brief Check portable operations and the explicit native capability boundaries.
 * @return Zero on success or the failing group number.
 */
int main() {
    using namespace XOS::Common;
    if (!IsValidUtf8("路径") || IsValidUtf8("\xc0\x80") || ToLowerAscii("AbC") != "abc" ||
        Path::NormPath("a/./b/../c") != "a/c") {
        return 1;
    }
    const auto date = Date::ParseIso8601("2024-02-29T23:30:00+01:30");
    if (!date || date->ToIsoString() != "2024-02-29T22:00:00.000Z" || GetUnixTimestamp() <= 0) {
        return 2;
    }
    const auto child = Process::Launch("unused");
    if (child || child.GetError() != std::errc::operation_not_supported || Process::CurrentId()) {
        return 3;
    }
    if (!TestTimer(Timer::Backend::HEAP) || !TestTimer(Timer::Backend::WHEEL)) {
        return 4;
    }
    std::array<std::byte, 513> bytes{};
    const auto error = FillRandomBytes(bytes);
#if !defined(__wasi__) && !defined(__EMSCRIPTEN__)
    if (error && error != std::errc::operation_not_supported) {
        return 5;
    }
#else
    if (error) {
        return 5;
    }
#endif
    if (!error) {
        const auto uuid = Uuid7();
        if (!uuid || uuid.GetValue().GetVersion() != 7) {
            return 6;
        }
    }
#ifdef __EMSCRIPTEN__
    constexpr std::array<std::uint8_t, 3> data{0, 42, 255};
    const auto write = WriteFileAtomically("/tmp/common-check", data);
    const auto read = ReadFile("/tmp/common-check", data.size());
    if (!write || !read || !std::ranges::equal(read.GetValue(), data)) {
        return 7;
    }
#else
    const auto read = ReadFile("unused", 16);
    const auto write = WriteFileAtomically("unused", {});
    if (read || write || read.GetError() != std::errc::operation_not_supported ||
        write.GetError() != std::errc::operation_not_supported) {
        return 7;
    }
#endif
#ifndef __wasi__
    const auto decoded = ParseJson("[true,42]");
    if (!decoded || ParseJson("[1,]")) {
        return 8;
    }
    const auto encoded = WriteJson(decoded.GetValue());
    if (!encoded || encoded.GetValue() != "[true,42]") {
        return 9;
    }
#endif
    std::puts("Common portable checks passed");
    return 0;
}
