/**
 * @file trace-event.h
 * @brief Fixed-size record shared by the trace buffer and scoped capture.
 */

#ifndef COMMON_DIAGNOSTICS_TRACE_EVENT_H
#define COMMON_DIAGNOSTICS_TRACE_EVENT_H

#include <array>
#include <cstdint>
#include <string_view>

namespace XOS::Common::Detail {

/**
 * @brief Stack- and ring-buffer-safe Chrome Trace Event record.
 */
struct TraceEvent {
    /**
     * @brief Chrome Trace Event phase carried by this record.
     */
    enum class Phase : char {
        /**
         * @brief Completed synchronous slice.
         */
        SLICE = 'X',

        /**
         * @brief Thread-scoped instant event.
         */
        INSTANT = 'I',

        /**
         * @brief Integral counter sample.
         */
        COUNTER = 'C',
    };

    /**
     * @brief Inline storage for the event name, sized in UTF-8 bytes.
     */
    std::array<char, 96> name_{};

    /**
     * @brief Inline storage for the event category, sized in UTF-8 bytes.
     */
    std::array<char, 48> category_{};

    /**
     * @brief Number of bytes occupied by the event name.
     */
    std::uint8_t name_bytes_ = 0;

    /**
     * @brief Number of bytes occupied by the event category.
     */
    std::uint8_t category_bytes_ = 0;

    /**
     * @brief Event start in microseconds relative to the recorder's steady origin.
     */
    std::int64_t timestamp_us_ = 0;

    /**
     * @brief Elapsed microseconds for a completed slice.
     */
    std::int64_t duration_us_ = 0;

    /**
     * @brief Integral value used by counter events.
     */
    std::int64_t counter_ = 0;

    /**
     * @brief A process-local lane assigned to the thread that captured the event.
     */
    std::int64_t thread_ = 0;

    /**
     * @brief Per-thread start order, used when multiple events share one timestamp.
     */
    std::uint64_t sequence_ = 0;

    /**
     * @brief Per-thread finish order for a slice endpoint sharing a timestamp.
     */
    std::uint64_t end_sequence_ = 0;

    /**
     * @brief Phase identifying the serialized event fields.
     */
    Phase phase_ = Phase::INSTANT;

    /**
     * @brief Borrow the copied trace name.
     * @return Name bytes valid for this record's lifetime.
     */
    [[nodiscard]] std::string_view Name() const noexcept {
        return {name_.data(), name_bytes_};
    }

    /**
     * @brief Borrow the copied trace category.
     * @return Category bytes valid for this record's lifetime.
     */
    [[nodiscard]] std::string_view Category() const noexcept {
        return {category_.data(), category_bytes_};
    }
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_DIAGNOSTICS_TRACE_EVENT_H
