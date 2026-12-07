/**
 * @file trace-recorder.h
 * @brief Records bounded in-process traces that can be opened in Perfetto.
 */

#ifndef COMMON_DIAGNOSTICS_TRACE_RECORDER_H
#define COMMON_DIAGNOSTICS_TRACE_RECORDER_H

#include "trace-scope.h"
#include "../types/result.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace XOS::Common {

/**
 * @brief Thread-safe in-process trace buffer with a fixed maximum event count.
 * @details Writers allocate no storage after construction. Full buffers replace the oldest
 *          completed event. Use one recorder per trace. Exports are independent snapshots.
 */
class TraceRecorder final {
public:

    /**
     * @brief Allocate storage for a fixed number of completed events.
     * @param capacity Maximum number of retained events. Must be positive.
     * @throws std::invalid_argument If capacity is zero.
     * @throws std::length_error If the requested buffer cannot be represented.
     * @throws std::bad_alloc If trace storage cannot be allocated.
     */
    explicit TraceRecorder(std::size_t capacity);

    /**
     * @brief Release the recorder and its stored events.
     */
    ~TraceRecorder();

    /**
     * @brief Disable copying of a recorder owner.
     * @param other Recorder that would be copied.
     */
    TraceRecorder(const TraceRecorder& other) = delete;

    /**
     * @brief Disable replacing a recorder through copy assignment.
     * @param other Recorder that would be copied.
     * @return This recorder.
     */
    TraceRecorder& operator=(const TraceRecorder& other) = delete;

    /**
     * @brief Start a synchronous slice on the current thread.
     * @param category UTF-8 label of at most 48 bytes, copied before returning.
     * @param name Nonempty UTF-8 label of at most 96 bytes, copied before returning.
     * @return Active scope or an empty value for invalid labels.
     */
    [[nodiscard]] TraceScope Begin(std::string_view category, std::string_view name) noexcept;

    /**
     * @brief Record a thread-scoped instant event.
     * @param category UTF-8 label of at most 48 bytes.
     * @param name Nonempty UTF-8 label of at most 96 bytes.
     * @return True when recorded, or false for invalid labels.
     */
    bool RecordInstant(std::string_view category, std::string_view name) noexcept;

    /**
     * @brief Record an integer sample on a named trace counter.
     * @param category UTF-8 label of at most 48 bytes.
     * @param name Nonempty UTF-8 label of at most 96 bytes.
     * @param value Signed value understood by the consumer of the trace.
     * @return True when recorded, or false for invalid labels.
     */
    bool
    RecordCounter(std::string_view category, std::string_view name, std::int64_t value) noexcept;

    /**
     * @brief Serialize a consistent snapshot as a Chrome Trace Event JSON document.
     * @return Owned JSON with clock-relative microseconds and the overwritten-event count,
     *         or a diagnostic if encoding fails.
     * @throws std::bad_alloc If snapshot or JSON storage cannot be allocated.
     */
    [[nodiscard]] Result<std::string, std::string_view> ExportChromeTrace() const;

    /**
     * @brief Serialize a consistent snapshot as a Perfetto TrackEvent protobuf file.
     * @return Owned binary bytes, operation_not_supported for crossing synchronous slices on
     *         one thread, or value_too_large if a value exceeds the trace format's limits.
     * @throws std::length_error If snapshot or encoded storage exceeds container capacity.
     * @throws std::bad_alloc If snapshot or encoded storage cannot be allocated.
     * @details Timestamps are relative to recorder creation. When the buffer has overwritten
     *          records, Common.TraceRecorder.overwritten_events reports the lost count.
     */
    [[nodiscard]] Result<std::vector<std::uint8_t>, std::errc> ExportPerfettoTrace() const;

private:

    /**
     * @brief Backing state referenced by both the recorder and outstanding trace scopes.
     */
    const std::shared_ptr<Detail::TraceState> state_;
};

}  // namespace XOS::Common

#endif  // COMMON_DIAGNOSTICS_TRACE_RECORDER_H
