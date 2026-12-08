/**
 * @file main.cc
 * @brief Links and exercises Common APIs using only the relocated SDK.
 */

#include <common/container/btree.h>
#include <common/container/sequence.h>
#include <common/container/swiss-table.h>
#include <common/crc/crc32c.h>
#include <common/files/temporary-directory.h>
#include <common/files/util.h>
#include <common/format/format.h>
#include <common/json/codec.h>
#include <common/numerics/int128.h>
#include <common/numerics/secure-random.h>
#include <common/strings/cord.h>
#include <common/strings/str_format.h>
#include <common/synchronization/barrier.h>
#include <common/synchronization/blocking_counter.h>
#include <common/synchronization/mutex.h>
#include <common/synchronization/notification.h>
#include <common/thread/event-looper.h>
#include <common/thread/task-thread.h>
#include <common/threading/parallel.h>
#include <common/time/date.h>
#include <common/timer/timer.h>
#include <common/types/source_location.h>
#include <common/types/span.h>

#include <absl/random/random.h>
#include <absl/status/statusor.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <sstream>
#include <string>
#include <type_traits>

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
    if (XOS::Common::Format("{:02d}", 7) != "07") {
        return 9;
    }
    namespace Support            = absl;
    const Support::uint128 large = Support::MakeUint128(2, 0);
    if (Support::Uint128High64(large / 2) != 1) {
        return 10;
    }
    static_assert(std::is_same_v<FixedArray<int>, absl::FixedArray<int>>);
    static_assert(std::is_same_v<InlinedVector<int, 2>, absl::InlinedVector<int, 2>>);
    static_assert(std::is_same_v<SmallVector<int, 2>, absl::InlinedVector<int, 2>>);
    static_assert(std::is_same_v<ChunkedQueue<int>, absl::chunked_queue<int>>);
    static_assert(std::is_same_v<FlatHashMap<int, int>, absl::flat_hash_map<int, int>>);
    static_assert(std::is_same_v<FlatHashSet<int>, absl::flat_hash_set<int>>);
    static_assert(std::is_same_v<NodeHashMap<int, int>, absl::node_hash_map<int, int>>);
    static_assert(std::is_same_v<NodeHashSet<int>, absl::node_hash_set<int>>);
    static_assert(std::is_same_v<LinkedHashMap<int, int>, absl::linked_hash_map<int, int>>);
    static_assert(std::is_same_v<LinkedHashSet<int>, absl::linked_hash_set<int>>);
    static_assert(std::is_same_v<BTreeMap<int, int>, absl::btree_map<int, int>>);
    static_assert(std::is_same_v<BTreeMultiMap<int, int>, absl::btree_multimap<int, int>>);
    static_assert(std::is_same_v<BTreeSet<int>, absl::btree_set<int>>);
    static_assert(std::is_same_v<BTreeMultiSet<int>, absl::btree_multiset<int>>);

    FixedArray<int, 4>    fixed(2, 1);
    InlinedVector<int, 2> values{1, 2, 3};
    FlatHashMap<int, int> hashed{
        {1, 2}
    };
    BTreeSet<int>        ordered{3, 1, 2};
    ChunkedQueue<int, 2> queued;
    queued.push_back(7);
    if (fixed.front() != 1 || values.back() != 3 || hashed.at(1) != 2 || *ordered.begin() != 1 ||
        queued.front() != 7) {
        return 15;
    }
    absl::BitGen              generator;
    const absl::StatusOr<int> sampled = absl::Uniform<int>(generator, 0, 16);
    if (!sampled.ok() || *sampled < 0 || *sampled >= 16) {
        return 16;
    }

    const Support::string_view sample   = "123456789";
    const auto                 checksum = Support::ComputeCrc32c(sample);
    if (checksum != Support::crc32c_t{0xe3069283U} ||
        Support::ConcatCrc32c(
            Support::ComputeCrc32c(sample.substr(0, 4)),
            Support::ComputeCrc32c(sample.substr(4)),
            5) != checksum ||
        Support::MakeConstSpan(data).size() != data.size() ||
        Support::SourceLocation::current().line() == 0) {
        return 14;
    }

    bool released = false;
    {
        auto cord = Support::MakeCordFromExternal("hello", [&] { released = true; });
        cord.Append(" world");
        if (cord != "hello world") {
            return 11;
        }
    }
    std::ostringstream stream;
    stream << Support::StreamFormat("%d", 1) << Support::StreamFormat("%d%d%d%d%d", 2, 3, 4, 5, 6);
    const std::wstring wide(70, L'x');
    if (!released || stream.str() != "123456" || Support::StrFormat("%ls", L"ok") != "ok" ||
        Support::StrFormat("%ls", wide.c_str()) != std::string(70, 'x')) {
        return 12;
    }

    Mutex mutex;
    {
        MutexLock guard(mutex);
        mutex.AssertHeld();
    }
    BlockingCounter remaining(1);
    remaining.DecrementCount();
    remaining.Wait();
    Notification notified;
    notified.Notify();
    Barrier barrier(1);
    if (!notified.HasBeenNotified() || !barrier.Block()) {
        return 13;
    }

    auto worker = TaskThread::Start();
    if (!worker) {
        return 17;
    }
    std::atomic<bool> ranOnWorker{false};
    auto&             taskThread = *worker.GetValue();
    if (!taskThread.TryPost([&] {
            ranOnWorker = TaskThread::CurrentTaskRunner().RunsTasksInCurrentSequence() &&
                          TaskThread::CurrentTimer();
        }) ||
        !taskThread.Stop() || !ranOnWorker) {
        return 18;
    }

    auto created = EventLooper::Create(EventLooper::Mode::TASKS);
    if (!created || !Timer::Current()->SetTimeout([&] { created.GetValue()->Quit(); })) {
        return 7;
    }
    const auto exit = created.GetValue()->Run();
    return exit && exit.GetValue() == 0 ? 0 : 8;
}
