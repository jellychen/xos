/**
 * @file trace-recorder.cc
 * @brief Captures and exports a bounded stream of Chrome Trace Event JSON records.
 */

#include "trace-recorder.h"
#include "trace-state.h"
#include "../json/codec.h"

#include <algorithm>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace XOS::Common {
namespace {

/**
 * @brief Construct a recording buffer after checking its required capacity.
 * @param capacity Maximum number of retained events.
 * @return Owned recorder state.
 * @throws std::invalid_argument If capacity is zero.
 * @throws std::bad_alloc If allocating the buffer fails.
 * @throws std::length_error If the buffer size cannot be represented.
 */
std::shared_ptr<Detail::TraceState> CreateTraceState(std::size_t capacity) {
    if (capacity == 0) {
        throw std::invalid_argument("TraceRecorder capacity must be positive");
    }
    return std::make_shared<Detail::TraceState>(capacity);
}

/**
 * @brief Convert a fixed record into one Chrome Trace Event JSON object.
 * @param event Completed trace record.
 * @param process OS process identifier.
 * @return Trace event object.
 * @throws std::bad_alloc If JSON storage cannot be allocated.
 */
Value MakeTraceValue(const Detail::TraceEvent& event, std::int64_t process) {
    Value::Object object;
    auto&         fields = object.entries_;
    fields.emplace("cat", Value(std::string(event.Category())));
    fields.emplace("name", Value(std::string(event.Name())));
    fields.emplace("ph", Value(std::string(1, static_cast<char>(event.phase_))));
    fields.emplace("pid", Value(process));
    fields.emplace("tid", Value(event.thread_));
    fields.emplace("ts", Value(event.timestamp_us_));
    switch (event.phase_) {
    case Detail::TraceEvent::Phase::SLICE:   fields.emplace("dur", Value(event.duration_us_)); break;
    case Detail::TraceEvent::Phase::INSTANT: fields.emplace("s", Value("t")); break;
    case Detail::TraceEvent::Phase::COUNTER: {
        Value::Object args;
        args.entries_.emplace("value", Value(event.counter_));
        fields.emplace("args", Value(std::move(args)));
        break;
    }
    }
    return Value(std::move(object));
}

}  // namespace

/**
 * @brief Allocate a fixed event ring.
 * @param capacity Positive maximum number of retained events.
 * @throws std::invalid_argument If capacity is zero.
 * @throws std::length_error If the buffer size cannot be represented.
 * @throws std::bad_alloc If the ring cannot be allocated.
 */
TraceRecorder::TraceRecorder(std::size_t capacity) : state_(CreateTraceState(capacity)) {
}

/**
 * @brief Release the recording buffer.
 */
TraceRecorder::~TraceRecorder() = default;

/**
 * @brief Sample the start time and copy event labels into a scoped recorder.
 * @param category Category label.
 * @param name Event name.
 * @return Active scope or no scope for invalid labels.
 */
TraceScope TraceRecorder::Begin(std::string_view category, std::string_view name) noexcept {
    return TraceScope(state_, category, name);
}

/**
 * @brief Capture an instant in the current thread's trace.
 * @param category Category label.
 * @param name Event name.
 * @return True for a stored event.
 */
bool TraceRecorder::RecordInstant(std::string_view category, std::string_view name) noexcept {
    Detail::TraceEvent event;
    if (!state_->InitializeEvent(event, Detail::TraceEvent::Phase::INSTANT, category, name)) {
        return false;
    }
    state_->Record(event);
    return true;
}

/**
 * @brief Capture an integer counter sample.
 * @param category Category label.
 * @param name Counter name.
 * @param value Counter sample.
 * @return True for a stored sample.
 */
bool TraceRecorder::RecordCounter(
    std::string_view category,
    std::string_view name,
    std::int64_t     value) noexcept {
    Detail::TraceEvent event;
    if (!state_->InitializeEvent(event, Detail::TraceEvent::Phase::COUNTER, category, name)) {
        return false;
    }
    event.counter_ = value;
    state_->Record(event);
    return true;
}

/**
 * @brief Copy a consistent snapshot and serialize it after releasing the recording lock.
 * @return Chrome Trace Event JSON or a JSON encoding error.
 * @throws std::bad_alloc If snapshot or output storage cannot be allocated.
 */
Result<std::string, std::string_view> TraceRecorder::ExportChromeTrace() const {
    std::int64_t overwritten;
    auto         snapshot = state_->CopyEvents(overwritten);

    // Scope completion order may differ from start order even at the same timestamp and depth.
    std::sort(snapshot.begin(), snapshot.end(), [](const auto& first, const auto& second) {
        return std::tie(first.timestamp_us_, first.thread_, first.sequence_) <
               std::tie(second.timestamp_us_, second.thread_, second.sequence_);
    });

    Value::Array events;
    events.reserve(snapshot.size());
    for (const auto& event : snapshot) {
        events.push_back(MakeTraceValue(event, state_->process_));
    }
    Value::Object metadata;
    metadata.entries_.emplace("overwrittenEvents", Value(overwritten));
    Value::Object document;
    document.entries_.emplace("displayTimeUnit", Value("ms"));
    document.entries_.emplace("metadata", Value(std::move(metadata)));
    document.entries_.emplace("traceEvents", Value(std::move(events)));
    return WriteJson(Value(std::move(document)));
}

}  // namespace XOS::Common
