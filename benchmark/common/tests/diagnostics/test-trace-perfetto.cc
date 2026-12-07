/**
 * @file test-trace-perfetto.cc
 * @brief Checks native Perfetto packet framing, ordering, loss and unsupported results.
 */

#include "../../../../common/diagnostics/trace-recorder.h"
#include "../../../../common/diagnostics/check.h"

#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

namespace XOS::Common::Tests {
namespace {

/**
 * @brief A field in one of the protobuf wire types emitted by the trace exporter.
 */
struct ProtoField {
    std::uint64_t                 number_ = 0;  ///< Field number or zero when absent.
    std::uint64_t                 value_  = 0;  ///< Decoded varint value.
    std::span<const std::uint8_t> bytes_;       ///< Borrowed length-delimited payload.
};

/**
 * @brief Decode a varint with bounds checks.
 * @param input Remaining bytes, advanced by the decoded field.
 * @return Decoded unsigned value.
 */
std::uint64_t ReadVarint(std::span<const std::uint8_t>& input) {
    std::uint64_t value = 0;
    for (unsigned shift = 0; shift < 64; shift += 7) {
        CHECK(!input.empty());
        const auto byte = input.front();
        input           = input.subspan(1);
        CHECK(shift < 63 || byte <= 1);
        value |= static_cast<std::uint64_t>(byte & 0x7f) << shift;
        if (byte < 0x80) {
            return value;
        }
    }
    CHECK(false);
}

/**
 * @brief Read the next field from a native trace.
 * @param input Remaining bytes, advanced past the field and payload.
 * @return Decoded field.
 */
ProtoField ReadField(std::span<const std::uint8_t>& input) {
    const auto tag = ReadVarint(input);
    CHECK((tag >> 3) != 0);
    if ((tag & 7) == 0) {
        return {.number_ = tag >> 3, .value_ = ReadVarint(input), .bytes_ = {}};
    }
    CHECK((tag & 7) == 2);
    const auto size = ReadVarint(input);
    CHECK(size <= input.size());
    const auto payload = input.first(static_cast<std::size_t>(size));
    input              = input.subspan(payload.size());
    return {.number_ = tag >> 3, .value_ = 0, .bytes_ = payload};
}

/**
 * @brief Find one field without copying the packet.
 * @param input Bytes in a single encoded message.
 * @param number Requested field number.
 * @return Matching field or an empty value when absent.
 */
ProtoField FindField(std::span<const std::uint8_t> input, unsigned number) {
    while (!input.empty()) {
        const auto field = ReadField(input);
        if (field.number_ == number) {
            return field;
        }
    }
    return {};
}

/**
 * @brief Obtain a borrowed string from a length-delimited field.
 * @param field Field holding UTF-8 bytes.
 * @return Borrowed UTF-8 view.
 */
std::string_view FieldText(const ProtoField& field) {
    return field.bytes_.empty()
               ? std::string_view{}
               : std::string_view(
                     reinterpret_cast<const char*>(field.bytes_.data()), field.bytes_.size());
}

/**
 * @brief Check that ring eviction produces a loss sample and complete retained slices.
 */
void TestPerfettoPackets() {
    constexpr auto kMinimum = std::numeric_limits<std::int64_t>::min();
    TraceRecorder  trace(5);
    for (int index = 0; index < 3; ++index) {
        CHECK(trace.RecordInstant("old", "expired"));
    }
    auto outer = trace.Begin("render", "outer");
    auto inner = trace.Begin("render", "inner");
    CHECK(trace.RecordInstant("render", "ready"));
    CHECK(inner.Finish());
    CHECK(trace.RecordCounter("render", "pending", kMinimum));
    CHECK(outer.Finish());
    CHECK(trace.RecordInstant({}, "adjacent"));

    const auto result = trace.ExportPerfettoTrace();
    const auto again  = trace.ExportPerfettoTrace();
    CHECK(result && again && result.GetValue() == again.GetValue());
    auto input = std::span<const std::uint8_t>(result.GetValue());

    constexpr std::array          kTypes{1U, 1U, 3U, 2U, 4U, 2U, 3U, 4U};
    std::vector<std::string_view> names;
    std::size_t                   descriptors       = 0;
    std::size_t                   recorded          = 0;
    std::uint64_t                 previousTimestamp = 0;
    std::uint64_t                 lane              = 0;
    while (!input.empty()) {
        const auto packet = ReadField(input);
        CHECK(packet.number_ == 1 && !packet.bytes_.empty());
        CHECK(FindField(packet.bytes_, 10).value_ != 0);
        const auto descriptor = FindField(packet.bytes_, 60);
        if (descriptor.number_ != 0) {
            ++descriptors;
            if (FieldText(FindField(descriptor.bytes_, 2)) == "pending") {
                const auto counter = FindField(descriptor.bytes_, 8);
                CHECK(FieldText(FindField(counter.bytes_, 2)) == "render");
            }
            continue;
        }
        const auto event = FindField(packet.bytes_, 11);
        CHECK(event.number_ == 11 && recorded < kTypes.size());
        const auto timestamp = FindField(packet.bytes_, 8);
        CHECK(timestamp.number_ == 8 && timestamp.value_ >= previousTimestamp);
        CHECK(FindField(packet.bytes_, 58).value_ == 11);
        previousTimestamp = timestamp.value_;

        const auto type  = FindField(event.bytes_, 9).value_;
        const auto track = FindField(event.bytes_, 11).value_;
        CHECK(track != 0 && type == kTypes[recorded]);
        if (type == 4) {
            const auto value = FindField(event.bytes_, 30);
            CHECK(value.number_ == 30 && track != lane);
            CHECK(value.value_ == (recorded == 4 ? static_cast<std::uint64_t>(kMinimum) : 3));
        } else {
            if (lane == 0) {
                lane = track;
            }
            CHECK(lane == track);
            const auto name = FieldText(FindField(event.bytes_, 23));
            if (!name.empty()) {
                names.push_back(name);
            }
        }
        ++recorded;
    }
    CHECK(descriptors == 4 && recorded == kTypes.size());
    CHECK(names == std::vector<std::string_view>({"outer", "inner", "ready", "adjacent"}));
}

/**
 * @brief Verify binary export reports unsupported when slices cross on one lane.
 */
void TestUnsupportedCrossingSlices() {
    TraceRecorder trace(4);
    const auto    empty = trace.ExportPerfettoTrace();
    CHECK(empty && !empty.GetValue().empty());

    auto first  = trace.Begin("work", "first");
    auto second = trace.Begin("work", "second");
    CHECK(first.Finish() && second.Finish());
    const auto binary = trace.ExportPerfettoTrace();
    CHECK(!binary && binary.GetError() == std::errc::operation_not_supported);
    CHECK(trace.ExportChromeTrace());
}

}  // namespace

/**
 * @brief Run the native Perfetto exporter regressions.
 */
void TestPerfettoTrace() {
    TestPerfettoPackets();
    TestUnsupportedCrossingSlices();
}

}  // namespace XOS::Common::Tests
