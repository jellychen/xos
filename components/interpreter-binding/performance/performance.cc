/**
 * @file performance.cc
 * @brief Exposes a monotonic clock and per-context user timing records.
 */

#include "performance.h"

#include "../../interpreter/interpreter.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::InterpreterBinding::Performance {

namespace {

using Interpreter::Undefined;
using Interpreter::Value;
using Milliseconds = std::chrono::duration<double, std::milli>;
using OptionalName = std::optional<std::string_view>;

/**
 * @brief JavaScript global, clock properties and User Timing methods.
 */
constexpr char kPerformance[]      = "performance";
constexpr char kTimeOrigin[]       = "timeOrigin";
constexpr char kNow[]              = "now";
constexpr char kMark[]             = "mark";
constexpr char kMeasure[]          = "measure";
constexpr char kGetEntries[]       = "getEntries";
constexpr char kGetEntriesByType[] = "getEntriesByType";
constexpr char kGetEntriesByName[] = "getEntriesByName";
constexpr char kClearMarks[]       = "clearMarks";
constexpr char kClearMeasures[]    = "clearMeasures";

/**
 * @brief Entry snapshot fields and options used to resolve measure endpoints.
 */
constexpr char kName[]      = "name";
constexpr char kEntryType[] = "entryType";
constexpr char kStartTime[] = "startTime";
constexpr char kDuration[]  = "duration";
constexpr char kDetail[]    = "detail";
constexpr char kStart[]     = "start";
constexpr char kEnd[]       = "end";

/**
 * @brief Validation errors reported to the calling script.
 */
constexpr char kInvalidTime[]        = "performance time must be finite and nonnegative";
constexpr char kInvalidMarkOptions[] = "performance.mark expects an options object";
constexpr char kInvalidMeasureOptions[] =
    "performance.measure expects mark names or one options object";
constexpr char kInvalidDuration[]   = "duration requires exactly one of start and end";
constexpr char kInvalidEndpoints[]  = "performance.measure endpoints are out of range";
constexpr char kUnknownMarkPrefix[] = "unknown performance mark: ";

/**
 * @brief One native record. Only the static entry type is borrowed.
 */
struct Entry {
    /**
     * @brief Name, static type label, millisecond timestamps and an owned detail snapshot.
     */
    std::string      name_;
    std::string_view type_;
    double           start_;
    double           duration_;
    Value            detail_;

    /**
     * @brief Materialize a fresh object so JS mutations cannot alter recorded data.
     * @return Snapshot in the same millisecond units as performance.now().
     */
    [[nodiscard]] Value Snapshot() const {
        return Value::Object({
            {     kName,     name_},
            {kEntryType,     type_},
            {kStartTime,    start_},
            { kDuration, duration_},
            {   kDetail,   detail_}
        });
    }
};

/**
 * @brief Validate an explicit start, end or duration without string coercion.
 * @param value Numeric input in milliseconds.
 * @return A nonnegative finite number.
 * @throws std::invalid_argument For an invalid time.
 */
double ReadTime(const Value& value) {
    const auto time = Interpreter::FromValue<double>(value);
    if (time < 0 || !std::isfinite(time)) {
        throw std::invalid_argument(kInvalidTime);
    }
    return time;
}

/**
 * @brief Keeps records in insertion order so repeated names resolve to the latest mark.
 */
class Timeline final {
public:

    /**
     * @brief Read elapsed time without consulting the wall clock.
     * @return Milliseconds since this extension was installed.
     */
    [[nodiscard]] double Now() const {
        return Milliseconds(std::chrono::steady_clock::now() - origin_).count();
    }

    /**
     * @brief Add a zero-duration mark at the current or supplied time.
     * @param name Mark name copied into the timeline.
     * @param options Optional object with startTime and detail.
     * @return Snapshot of the new mark.
     */
    Value Mark(std::string_view name, const std::optional<Value>& options) {
        if (options && !options->IsObject()) {
            throw std::invalid_argument(kInvalidMarkOptions);
        }
        const auto* start = options ? options->Find(kStartTime) : nullptr;
        return Record(
            name, kMark, start ? ReadTime(*start) : Now(), 0, options ? &*options : nullptr);
    }

    /**
     * @brief Resolve both endpoints before adding a measure.
     * @param name Measure name.
     * @param startOrOptions Start mark name or an object with start, end, duration and detail.
     * @param endMark Optional end mark for the positional form.
     * @return Snapshot of the completed measure.
     * @throws std::invalid_argument For missing marks or inconsistent timing options.
     */
    Value Measure(
        std::string_view            name,
        const std::optional<Value>& startOrOptions,
        OptionalName                endMark) {
        if (!startOrOptions || startOrOptions->IsString()) {
            const auto start = startOrOptions ? FindMark(*startOrOptions->GetString()) : 0;
            const auto end   = endMark ? FindMark(*endMark) : Now();
            return Record(name, kMeasure, start, end - start, nullptr);
        }
        if (!startOrOptions->IsObject() || endMark) {
            throw std::invalid_argument(kInvalidMeasureOptions);
        }
        const auto& options  = *startOrOptions;
        const auto* start    = options.Find(kStart);
        const auto* end      = options.Find(kEnd);
        const auto* duration = options.Find(kDuration);
        if (duration) {
            if ((start && end) || (!start && !end)) {
                throw std::invalid_argument(kInvalidDuration);
            }
            const auto length = ReadTime(*duration);
            const auto from   = start ? Resolve(*start) : Resolve(*end) - length;
            if (from < 0 || !std::isfinite(from + length)) {
                throw std::invalid_argument(kInvalidEndpoints);
            }
            return Record(name, kMeasure, from, length, &options);
        }
        const auto from = start ? Resolve(*start) : 0;
        const auto to   = end ? Resolve(*end) : Now();
        return Record(name, kMeasure, from, to - from, &options);
    }

    /**
     * @brief Query by name and type while keeping equal timestamps in insertion order.
     * @param name Optional exact name, including an empty name.
     * @param type Optional entry type.
     * @return Independent snapshots ordered by startTime.
     */
    [[nodiscard]] Value Entries(OptionalName name, OptionalName type) const {
        std::vector<const Entry*> selected;
        for (const auto& entry : entries_) {
            if ((!name || entry.name_ == *name) && (!type || entry.type_ == *type)) {
                selected.push_back(&entry);
            }
        }
        std::ranges::stable_sort(selected, {}, &Entry::start_);
        std::vector<Value> result;
        result.reserve(selected.size());
        for (const auto* entry : selected) {
            result.push_back(entry->Snapshot());
        }
        return Value::TakeArray(std::move(result));
    }

    /**
     * @brief Remove matching records without changing the origin or the other entry type.
     * @param type Entry type to remove.
     * @param name Optional name filter.
     * @return JavaScript undefined.
     */
    Undefined Clear(std::string_view type, OptionalName name) {
        std::erase_if(entries_, [&](const Entry& entry) {
            return entry.type_ == type && (!name || entry.name_ == *name);
        });
        return {};
    }

private:

    /**
     * @brief Resolve the newest matching mark, even when its supplied timestamp is earlier.
     * @param name Exact mark name.
     * @return Mark start time.
     * @throws std::invalid_argument When there is no matching mark.
     */
    [[nodiscard]] double FindMark(std::string_view name) const {
        for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) {
            if (it->type_ == kMark && it->name_ == name) {
                return it->start_;
            }
        }
        throw std::invalid_argument(kUnknownMarkPrefix + std::string(name));
    }

    /**
     * @brief Interpret a named or numeric endpoint from a measure options object.
     * @param value String mark name or number of milliseconds.
     * @return Resolved time in milliseconds.
     */
    [[nodiscard]] double Resolve(const Value& value) const {
        const auto name = value.GetString();
        return name ? FindMark(*name) : ReadTime(value);
    }

    /**
     * @brief Save a validated record with an owned copy of any detail data.
     * @param name Name borrowed from the native call.
     * @param type Static mark or measure label.
     * @param start Start time in milliseconds.
     * @param duration Length in milliseconds.
     * @param options Optional source of the detail field.
     * @return Snapshot of the inserted entry.
     */
    Value Record(
        std::string_view name,
        std::string_view type,
        double           start,
        double           duration,
        const Value*     options) {
        const auto* detail = options ? options->Find(kDetail) : nullptr;
        Entry       entry{std::string(name), type, start, duration, detail ? *detail : Value{}};
        auto        result = entry.Snapshot();
        entries_.push_back(std::move(entry));
        return result;
    }

    /**
     * @brief Steady origin and insertion-ordered records for a single context.
     */
    const std::chrono::steady_clock::time_point origin_ = std::chrono::steady_clock::now();
    std::vector<Entry>                          entries_;
};

}  // namespace

/**
 * @brief Sample a context-local origin and publish the corresponding clock.
 * @param interpreter Target context on the current thread.
 * @return SUPPORTED once the clock is published.
 * @throws std::invalid_argument If the performance global already exists.
 * @throws std::runtime_error If the runtime cannot publish the binding.
 */
SystemSupport Install(Interpreter::Interpreter& interpreter) {
    /**
     * @brief Pair the monotonic starting point with its Unix epoch timestamp in milliseconds.
     */
    const auto   timeline = std::make_shared<Timeline>();
    const double timeOrigin =
        Milliseconds(std::chrono::system_clock::now().time_since_epoch()).count();

    /*
     * Detached functions retain their timeline without keeping the interpreter alive.
     */
    interpreter.Bind(
        kPerformance,
        {
            {kTimeOrigin, timeOrigin},
            {kNow, [timeline] { return timeline->Now(); }},
            {kMark,
             [timeline](std::string_view name, const std::optional<Value>& options) {
                 return timeline->Mark(name, options);
             }},
            {kMeasure,
             [timeline](
                 std::string_view name, const std::optional<Value>& start, OptionalName end) {
                 return timeline->Measure(name, start, end);
             }},
            {kGetEntries, [timeline] { return timeline->Entries({}, {}); }},
            {kGetEntriesByType,
             [timeline](std::string_view type) { return timeline->Entries({}, type); }},
            {kGetEntriesByName,
             [timeline](std::string_view name, OptionalName type) {
                 return timeline->Entries(name, type);
             }},
            {kClearMarks, [timeline](OptionalName name) { return timeline->Clear(kMark, name); }},
            {kClearMeasures,
             [timeline](OptionalName name) { return timeline->Clear(kMeasure, name); }}
    });
    return SystemSupport::SUPPORTED;
}

}  // namespace XOS::InterpreterBinding::Performance
