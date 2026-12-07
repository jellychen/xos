/**
 * @file test-trace-recorder.cc
 * @brief Verifies trace scope ownership, event encoding and bounded concurrent capture.
 */

#include "../../../../common/diagnostics/trace-recorder.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/json/codec.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Read a required field from a decoded trace value.
 * @tparam T Expected scalar type.
 * @param object Decoded trace object.
 * @param key Required field name.
 * @return Borrowed scalar for the lifetime of the object.
 */
template <class T>
const T& ReadScalar(const Value& object, std::string_view key) {
    const auto* field = object.Find(key);
    CHECK(field != nullptr);
    const auto* scalar = field->GetScalar<T>();
    CHECK(scalar != nullptr);
    return *scalar;
}

/**
 * @brief Export and parse a JSON snapshot through Common's public codec.
 * @param trace Recorder to snapshot.
 * @return Owned snapshot.
 */
Value ReadSnapshot(const TraceRecorder& trace) {
    const auto json = trace.ExportChromeTrace();
    CHECK(json);
    auto snapshot = ParseJson(json.GetValue());
    CHECK(snapshot);
    return std::move(snapshot).GetValue();
}

/**
 * @brief Read the events array retained by a snapshot.
 * @param snapshot Owned parsed trace snapshot.
 * @return Borrowed array for the snapshot lifetime.
 */
const Value::Array& ReadEvents(const Value& snapshot) {
    const auto* events = snapshot.Find("traceEvents");
    CHECK(events && events->GetArray());
    return *events->GetArray();
}

/**
 * @brief Read the overwrite count retained by a snapshot.
 * @param snapshot Owned parsed trace snapshot.
 * @return Number of overwritten completed events.
 */
std::int64_t ReadOverwritten(const Value& snapshot) {
    const auto* metadata = snapshot.Find("metadata");
    CHECK(metadata != nullptr);
    return ReadScalar<std::int64_t>(*metadata, "overwrittenEvents");
}

/**
 * @brief Verify UTF-8 labels, borrowed input lifetime, and event field semantics.
 */
void TestTraceEncoding() {
    TraceRecorder trace(8);
    {
        std::string category = "check\"\n";
        std::string name     = "outer-\xe4\xb8\xad";
        auto        outer    = trace.Begin(category, name);
        CHECK(outer);
        category.clear();
        name.assign("reused");
        auto inner = trace.Begin("io", "inner");
        CHECK(inner);
        CHECK(trace.RecordInstant({}, "ready"));
        auto moved = std::move(inner);
        CHECK(!inner && moved.Finish() && !moved.Finish());
        CHECK(trace.RecordCounter("io", "count", std::numeric_limits<std::int64_t>::min()));
    }

    CHECK(!trace.Begin("category", ""));
    CHECK(!trace.RecordInstant("category", std::string(97, 'x')));
    CHECK(!trace.RecordCounter(std::string(49, 'x'), "count", 0));
    CHECK(!trace.RecordInstant("\xff", "bad-label"));
    const auto  snapshot = ReadSnapshot(trace);
    const auto& events   = ReadEvents(snapshot);
    CHECK(events.size() == 4 && ReadOverwritten(snapshot) == 0);
    CHECK(ReadScalar<std::string>(events[0], "cat") == "check\"\n");
    CHECK(ReadScalar<std::string>(events[0], "name") == "outer-\xe4\xb8\xad");
    CHECK(ReadScalar<std::string>(events[0], "ph") == "X");
    CHECK(ReadScalar<std::string>(events[1], "name") == "inner");
    CHECK(ReadScalar<std::string>(events[1], "ph") == "X");
    CHECK(ReadScalar<std::string>(events[2], "s") == "t");
    CHECK(ReadScalar<std::string>(events[2], "ph") == "I");
    CHECK(ReadScalar<std::string>(events[3], "ph") == "C");
    const auto* args = events[3].Find("args");
    CHECK(
        args &&
        ReadScalar<std::int64_t>(*args, "value") == std::numeric_limits<std::int64_t>::min());
    const auto start         = ReadScalar<std::int64_t>(events[0], "ts");
    const auto duration      = ReadScalar<std::int64_t>(events[0], "dur");
    const auto innerStart    = ReadScalar<std::int64_t>(events[1], "ts");
    const auto innerDuration = ReadScalar<std::int64_t>(events[1], "dur");
    CHECK(start >= 0 && duration >= 0 && innerDuration >= 0);
    CHECK(innerStart >= start && innerStart + innerDuration <= start + duration);
}

/**
 * @brief Verify that stale and off-thread scopes cannot publish synchronous slices.
 */
void TestTraceScopeLifetime() {
    std::optional<TraceScope> orphan;
    bool                      invalidCapacity = false;
    try {
        const TraceRecorder empty(0);
    } catch (const std::invalid_argument&) {
        invalidCapacity = true;
    }
    CHECK(invalidCapacity);
    {
        TraceRecorder trace(2);
        orphan.emplace(trace.Begin("io", "orphan"));
        auto        scope = trace.Begin("io", "off-thread");
        std::thread worker([moved = std::move(scope)]() mutable { CHECK(!moved.Finish()); });
        worker.join();
        const auto snapshot = ReadSnapshot(trace);
        CHECK(ReadEvents(snapshot).empty());
    }
    CHECK(orphan && !*orphan && !orphan->Finish());
}

/**
 * @brief Verify ring replacement, stable thread lanes and consistent snapshots during writes.
 */
void TestConcurrentTrace() {
    constexpr std::size_t             kThreads   = 4;
    constexpr std::size_t             kPerThread = 1024;
    constexpr std::size_t             kCapacity  = 47;
    std::array<std::thread, kThreads> writers;
    std::atomic<std::size_t>          remaining{kThreads};
    TraceRecorder                     trace(kCapacity);
    CHECK(trace.RecordInstant("main", "old"));
    for (auto& writer : writers) {
        writer = std::thread([&] {
            for (std::size_t i = 0; i < kPerThread; ++i) {
                CHECK(
                    trace.RecordCounter("workers", "completed", static_cast<std::int64_t>(i)));
            }
            --remaining;
        });
    }
    do {
        const auto  snapshot = ReadSnapshot(trace);
        const auto& events   = ReadEvents(snapshot);
        CHECK(events.size() <= kCapacity);
        CHECK(ReadOverwritten(snapshot) == 0 || events.size() == kCapacity);
    } while (remaining.load() != 0);
    for (auto& writer : writers) {
        writer.join();
    }
    constexpr std::array kNames{"one", "two", "three", "four"};
    for (std::size_t index = 0; index < kThreads; ++index) {
        writers[index] = std::thread([&, index] {
            CHECK(trace.RecordInstant("lanes", kNames[index]));
            CHECK(trace.RecordInstant("lanes", kNames[index]));
        });
    }
    for (auto& writer : writers) {
        writer.join();
    }
    const auto  snapshot = ReadSnapshot(trace);
    const auto& events   = ReadEvents(snapshot);
    CHECK(events.size() == kCapacity);
    CHECK(ReadOverwritten(snapshot) == 1 + kThreads * (kPerThread + 2) - kCapacity);

    std::array<std::int64_t, kThreads> lanes{};
    std::array<int, kThreads>          counts{};
    std::int64_t                       lastTimestamp = -1;
    for (const auto& event : events) {
        const auto  timestamp = ReadScalar<std::int64_t>(event, "ts");
        const auto& category  = ReadScalar<std::string>(event, "cat");
        CHECK(timestamp >= lastTimestamp && category != "main");
        lastTimestamp = timestamp;
        if (category == "lanes") {
            const auto& name = ReadScalar<std::string>(event, "name");
            const auto  lane = ReadScalar<std::int64_t>(event, "tid");
            for (std::size_t index = 0; index < kThreads; ++index) {
                if (name == kNames[index]) {
                    CHECK(lanes[index] == 0 || lanes[index] == lane);
                    lanes[index] = lane;
                    ++counts[index];
                    break;
                }
            }
        }
    }
    for (std::size_t index = 0; index < kThreads; ++index) {
        CHECK(counts[index] == 2 && lanes[index] > 0);
        for (std::size_t other = 0; other < index; ++other) {
            CHECK(lanes[index] != lanes[other]);
        }
    }
}

}  // namespace

/**
 * @brief Run recorder encoding, resource lifetime and concurrency regressions.
 */
void TestTraceRecorder() {
    TestTraceEncoding();
    TestTraceScopeLifetime();
    TestConcurrentTrace();
}

}  // namespace XOS::Common::Tests
