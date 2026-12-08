/**
 * @file trace-perfetto.cc
 * @brief Encodes completed Common trace events as standalone Perfetto TrackEvent packets.
 */

#include "trace-recorder.h"
#include "trace-state.h"

#include <algorithm>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <tuple>
#include <utility>

namespace XOS::Common {
namespace {

/**
 * @brief Borrow one boundary of a completed slice or one instant or counter sample.
 */
struct TraceEndpoint {
    /**
     * @brief Borrowed from the export snapshot.
     */
    const Detail::TraceEvent* event_;
    /**
     * @brief True for a slice's end boundary.
     */
    bool finishes_;

    /**
     * @brief Read the boundary timestamp in the recorder's timebase.
     * @return Microseconds relative to recorder construction.
     */
    [[nodiscard]] std::int64_t Timestamp() const noexcept {
        return event_->timestamp_us_ + (finishes_ ? event_->duration_us_ : 0);
    }

    /**
     * @brief Order two events on the same lane at the same timestamp.
     * @return Sequence assigned when this boundary was recorded.
     */
    [[nodiscard]] std::uint64_t Sequence() const noexcept {
        return finishes_ ? event_->end_sequence_ : event_->sequence_;
    }
};

/**
 * @brief Binary protobuf buffers used only during export.
 */
using Bytes = std::vector<std::uint8_t>;

/**
 * @brief Result of encoding a standalone Perfetto trace snapshot.
 */
using ExportResult = Result<Bytes, std::errc>;

// Identifiers reserved within this standalone trace for its process and recorder metadata.
constexpr std::uint64_t kProcessTrack = 1;
constexpr std::uint64_t kLossTrack    = 2;

// These values are the public TrackEvent.Type enum in Perfetto's protobuf schema.
constexpr unsigned kSliceBegin = 1;
constexpr unsigned kSliceEnd   = 2;
constexpr unsigned kInstant    = 3;
constexpr unsigned kCounter    = 4;

/**
 * @brief Append one unsigned protobuf varint.
 * @param output Destination buffer.
 * @param value Unsigned wire representation.
 */
void WriteVarint(Bytes& output, std::uint64_t value) {
    while (value > 0x7f) {
        output.push_back(static_cast<std::uint8_t>((value & 0x7f) | 0x80));
        value >>= 7;
    }
    output.push_back(static_cast<std::uint8_t>(value));
}

/**
 * @brief Append a protobuf varint field.
 * @param output Destination buffer.
 * @param field Field number in the message schema.
 * @param value Unsigned wire representation, including two's complement for int64.
 */
void WriteInteger(Bytes& output, unsigned field, std::uint64_t value) {
    WriteVarint(output, static_cast<std::uint64_t>(field) << 3);
    WriteVarint(output, value);
}

/**
 * @brief Append a length-delimited field header.
 * @param output Destination buffer.
 * @param field Field number in the message schema.
 * @param size Number of following bytes.
 */
void WriteLength(Bytes& output, unsigned field, std::size_t size) {
    WriteVarint(output, (static_cast<std::uint64_t>(field) << 3) | 2);
    WriteVarint(output, size);
}

/**
 * @brief Append a nested protobuf message.
 * @param output Destination buffer.
 * @param field Field number in the message schema.
 * @param child Borrowed serialized child message.
 */
void WriteMessage(Bytes& output, unsigned field, std::span<const std::uint8_t> child) {
    WriteLength(output, field, child.size());
    if (!child.empty()) {
        output.insert(output.end(), child.begin(), child.end());
    }
}

/**
 * @brief Append nonempty UTF-8 text from a recorder label.
 * @param output Destination buffer.
 * @param field Field number in the message schema.
 * @param text Borrowed validated UTF-8 bytes.
 */
void WriteString(Bytes& output, unsigned field, std::string_view text) {
    if (!text.empty()) {
        WriteLength(output, field, text.size());
        output.insert(output.end(), text.begin(), text.end());
    }
}

/**
 * @brief Owns a standalone binary trace and reuses scratch buffers for its packets.
 * @details Field numbers follow Perfetto's public Trace, TracePacket, TrackDescriptor,
 *          TrackEvent, ProcessDescriptor and CounterDescriptor protobuf definitions.
 */
class PerfettoWriter final {
public:

    /**
     * @brief Declare the process owning the recording's tracks.
     * @param process Process identifier captured when the recorder was created.
     */
    void AddProcess(std::uint64_t process) {
        details_.clear();
        message_.clear();
        WriteInteger(details_, 1, process);        // ProcessDescriptor.pid
        WriteInteger(message_, 1, kProcessTrack);  // TrackDescriptor.uuid
        WriteMessage(message_, 3, details_);       // TrackDescriptor.process
        AppendPacket(60, std::nullopt);            // TracePacket.track_descriptor
    }

    /**
     * @brief Declare a track within the recorded process.
     * @param track Unique track identifier.
     * @param name Track display name.
     * @param counterCategory Engaged for counter tracks, with an optional UTF-8 category.
     */
    void AddTrack(
        std::uint64_t                   track,
        std::string_view                name,
        std::optional<std::string_view> counterCategory = std::nullopt) {
        message_.clear();
        WriteInteger(message_, 1, track);
        WriteString(message_, 2, name);            // TrackDescriptor.name
        WriteInteger(message_, 5, kProcessTrack);  // TrackDescriptor.parent_uuid
        if (counterCategory) {
            details_.clear();
            WriteString(details_, 2, *counterCategory);  // CounterDescriptor.categories
            // Equal display names in different categories still identify distinct counters.
            WriteInteger(message_, 15, 2);        // SIBLING_MERGE_BEHAVIOR_NONE
            WriteMessage(message_, 8, details_);  // TrackDescriptor.counter
        }
        AppendPacket(60, std::nullopt);
    }

    /**
     * @brief Write one slice boundary or instant on its process-local lane.
     * @param track Track identifier.
     * @param endpoint Borrowed event boundary to write.
     */
    void AddEndpoint(std::uint64_t track, const TraceEndpoint& endpoint) {
        const auto& event = *endpoint.event_;
        const auto  type  = endpoint.finishes_                                 ? kSliceEnd
                            : event.phase_ == Detail::TraceEvent::Phase::SLICE ? kSliceBegin
                                                                               : kInstant;
        StartEvent(track, type);
        if (!endpoint.finishes_) {
            WriteString(message_, 22, event.Category());  // TrackEvent.categories
            WriteString(message_, 23, event.Name());      // TrackEvent.name
        }
        AppendPacket(11, endpoint.Timestamp());  // TracePacket.track_event
    }

    /**
     * @brief Write one integral counter sample.
     * @param track Identifier of a declared counter track.
     * @param timestamp Timestamp in recorder-relative microseconds.
     * @param value Signed integer sample.
     */
    void AddCounter(std::uint64_t track, std::int64_t timestamp, std::int64_t value) {
        StartEvent(track, kCounter);
        WriteInteger(message_, 30, static_cast<std::uint64_t>(value));  // TrackEvent.counter_value
        AppendPacket(11, timestamp);
    }

    /**
     * @brief Transfer ownership of the encoded trace.
     * @return Owned binary bytes.
     */
    [[nodiscard]] Bytes TakeTrace() && noexcept {
        return std::move(trace_);
    }

private:

    /**
     * @brief Start a TrackEvent with explicit type and track association.
     * @param track Identifier of the event's declared track.
     * @param type TrackEvent.Type value.
     */
    void StartEvent(std::uint64_t track, unsigned type) {
        message_.clear();
        WriteInteger(message_, 9, type);    // TrackEvent.type
        WriteInteger(message_, 11, track);  // TrackEvent.track_uuid
    }

    /**
     * @brief Wrap the current message in a TracePacket and append it to the file.
     * @param field Type of packet payload.
     * @param timestamp Recorder-relative microseconds, absent for descriptors.
     */
    void AppendPacket(unsigned field, std::optional<std::int64_t> timestamp) {
        packet_.clear();
        WriteInteger(packet_, 10, 1);  // TracePacket.trusted_packet_sequence_id
        if (timestamp) {
            WriteInteger(packet_, 8, static_cast<std::uint64_t>(*timestamp) * 1000);
            WriteInteger(
                packet_, 58, 11);  // TracePacket.timestamp_clock_id, BUILTIN_CLOCK_TRACE_FILE
        }
        WriteMessage(packet_, field, message_);
        WriteMessage(trace_, 1, packet_);  // Trace.packet
    }

    /**
     * @brief Reusable protobuf buffer for the nested track descriptor.
     */
    Bytes details_;

    /**
     * @brief Reusable protobuf buffer for a track descriptor or event.
     */
    Bytes message_;

    /**
     * @brief Reusable protobuf buffer that wraps the current message in a trace packet.
     */
    Bytes packet_;

    /**
     * @brief Completed file bytes.
     */
    Bytes trace_;
};

}  // namespace

/**
 * @brief Take one consistent snapshot and encode it with native Perfetto TrackEvents.
 * @return Binary trace or an explicit error if a slice or value cannot be represented.
 * @throws std::length_error If container capacity is exhausted.
 * @throws std::bad_alloc If snapshot or encoded output allocation fails.
 */
Result<std::vector<std::uint8_t>, std::errc> TraceRecorder::ExportPerfettoTrace() const {
    std::int64_t overwritten;
    const auto   snapshot = state_->CopyEvents(overwritten);

    // Sort small references instead of moving the fixed-size records and their inline labels.
    std::vector<TraceEndpoint> endpoints;
    endpoints.reserve(snapshot.size() * 2);
    for (const auto& event : snapshot) {
        endpoints.push_back({&event, false});
        if (event.phase_ == Detail::TraceEvent::Phase::SLICE) {
            endpoints.push_back({&event, true});
        }
    }
    std::sort(endpoints.begin(), endpoints.end(), [](const auto& first, const auto& second) {
        return std::tuple(first.Timestamp(), first.event_->thread_, first.Sequence()) <
               std::tuple(second.Timestamp(), second.event_->thread_, second.Sequence());
    });

    constexpr auto kMaximumTimestamp = std::numeric_limits<std::int64_t>::max() / 1000;
    const auto     lastTimestamp     = endpoints.empty() ? 0 : endpoints.back().Timestamp();
    if (lastTimestamp > kMaximumTimestamp ||
        state_->process_ > std::numeric_limits<std::int32_t>::max()) {
        return ExportResult::Failure(std::errc::value_too_large);
    }

    // Track values own only the open-slice stack. Counter keys borrow the snapshot's strings.
    std::map<std::int64_t, std::pair<std::uint64_t, std::vector<const Detail::TraceEvent*>>> lanes;
    std::map<std::pair<std::string_view, std::string_view>, std::uint64_t> counters;
    std::uint64_t  nextTrack = kLossTrack + 1;
    PerfettoWriter writer;
    writer.AddProcess(static_cast<std::uint64_t>(state_->process_));
    for (const auto& endpoint : endpoints) {
        const auto& event = *endpoint.event_;
        if (event.phase_ == Detail::TraceEvent::Phase::COUNTER) {
            const auto [counter, added] =
                counters.try_emplace(std::pair(event.Category(), event.Name()), nextTrack);
            if (added) {
                ++nextTrack;
                writer.AddTrack(counter->second, event.Name(), event.Category());
            }
            writer.AddCounter(counter->second, endpoint.Timestamp(), event.counter_);
            continue;
        }

        const auto [lane, added] =
            lanes.try_emplace(event.thread_, nextTrack, std::vector<const Detail::TraceEvent*>{});
        auto& [track, openSlices] = lane->second;
        if (added) {
            ++nextTrack;
            writer.AddTrack(track, "Thread " + std::to_string(event.thread_));
        }
        if (event.phase_ == Detail::TraceEvent::Phase::SLICE) {
            if (endpoint.finishes_) {
                // A Perfetto end closes the innermost slice on its track.
                if (openSlices.empty() || openSlices.back() != &event) {
                    return ExportResult::Failure(std::errc::operation_not_supported);
                }
                openSlices.pop_back();
            } else {
                openSlices.push_back(&event);
            }
        }
        writer.AddEndpoint(track, endpoint);
    }

    if (overwritten > 0) {
        writer.AddTrack(kLossTrack, "Common.TraceRecorder.overwritten_events", "common.trace");
        writer.AddCounter(kLossTrack, lastTimestamp, overwritten);
    }
    return ExportResult::Success(std::move(writer).TakeTrace());
}

}  // namespace XOS::Common
