/**
 * @file main.cc
 * @brief Links and exercises Common APIs using only the relocated SDK.
 */

#include <common/files/temporary-directory.h>
#include <common/files/util.h>
#include <common/json/codec.h>
#include <common/numerics/secure-random.h>
#include <common/thread/event-looper.h>
#include <common/threading/parallel.h>
#include <common/time/date.h>
#include <common/timer/timer.h>

#include <algorithm>
#include <array>
#include <cstddef>

#if __has_include(<common/thread/backend/posix/io-run-loop.h>) && \
    !defined(COMMON_HAS_POSIX_IO_RUN_LOOP)
#error The installed target did not export POSIX event loop availability.
#endif
#if __has_include(<common/thread/backend/windows/io-run-loop.h>) && \
    (!defined(COMMON_HAS_WINDOWS_RUN_LOOP) || !defined(COMMON_HAS_WINDOWS_IO_RUN_LOOP))
#error The installed target did not export Win32 event loop availability.
#endif

/**
 * @brief Verify external linking, SDK resource creation and task delivery.
 * @return Zero on success, or the failing API group.
 */
int main() {
    using namespace XOS::Common;
    const auto temporary = TemporaryDirectory::Create();
    if (!temporary) {
        return 1;
    }

    const std::array<std::uint8_t, 3> data{0x58, 0x00, 0x53};
    const auto                        file = temporary.GetValue().Path() / "common-sdk.bin";
    if (!WriteFileAtomically(file, data)) {
        return 2;
    }
    const auto read = ReadFile(file, data.size());
    if (!read ||
        !std::equal(data.begin(), data.end(), read.GetValue().begin(), read.GetValue().end())) {
        return 3;
    }

    const auto document = ParseJson(R"({"sdk":true})");
    if (!document || !WriteJson(document.GetValue()) || Date::Now().ToIsoString().empty()) {
        return 4;
    }
    std::array<std::byte, 16> random{};
    if (FillRandomBytes(random)) {
        return 5;
    }
    std::array<int, 64> indices{};
    Threading::ParallelFor(
        std::size_t{0}, indices.size(), [&](std::size_t index) { indices[index] = 1; });
    if (!std::all_of(indices.begin(), indices.end(), [](int set) { return set == 1; })) {
        return 6;
    }

    auto created = EventLooper::Create(EventLooper::Mode::TASKS);
    if (!created || !Timer::Current()->SetTimeout([&] { created.GetValue()->Quit(); })) {
        return 7;
    }
    const auto exit = created.GetValue()->Run();
    return exit && exit.GetValue() == 0 ? 0 : 8;
}
