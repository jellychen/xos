/**
 * @file file-reader.cc
 * @brief Parses classic PCAP and PCAPNG files with bounded storage.
 */

#include "file-reader.h"
#include "link.h"
#include "core/error.h"

#include "common/files/file.h"
#include "common/memory/endian.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <string_view>
#include <utility>
#include <vector>

namespace Net::Detail {
namespace {

using Bytes        = std::span<const std::uint8_t>;
using AppendPacket = std::function<void(CapturedPacket&&)>;
using std::chrono::microseconds;

// Structural IDs are byte order independent for the section header alone.
constexpr std::uint32_t kSectionBlock        = 0x0A0D0D0A;
constexpr std::uint32_t kByteOrderMagic      = 0x1A2B3C4D;
constexpr std::uint32_t kInterfaceBlock      = 1;
constexpr std::uint32_t kLegacyPacketBlock   = 2;
constexpr std::uint32_t kSimplePacketBlock   = 3;
constexpr std::uint32_t kEnhancedPacketBlock = 6;
constexpr std::size_t   kMaxCaptureRecord    = 16 * 1024 * 1024;
constexpr std::size_t   kMaxInterfaces       = 4096;

/**
 * @brief Abort at the first malformed record to avoid returning an incomplete snapshot.
 * @param reason Diagnostic describing the failed check.
 * @throws Error With capture-file context.
 */
[[noreturn]] void InvalidCapture(std::string_view reason) {
    throw Error(ErrorKind::TRANSPORT, "Invalid capture file: " + std::string(reason));
}

/**
 * @brief Buffer small reads so record parsing does not issue one syscall per field.
 */
class CaptureInput final {
public:

    /**
     * @brief Retain the already-opened regular file for the duration of parsing.
     * @param file Readable regular file to take ownership of.
     */
    explicit CaptureInput(XOS::Common::File file) : file_(std::move(file)) {
    }

    /**
     * @brief Fill a caller buffer, distinguishing clean EOF from a partial record.
     * @param out Borrowed writable buffer.
     * @return True when all bytes were read or false when EOF preceded the first byte.
     * @throws Error If a read failed or EOF interrupted the requested byte range.
     */
    bool Read(std::span<std::uint8_t> out) {
        bool copied = false;
        while (!out.empty()) {
            if (available_.empty()) {
                auto result = file_.Read(buffer_);
                if (!result) {
                    throw Error(
                        ErrorKind::TRANSPORT,
                        "Cannot read capture file: " + result.GetError().message());
                }
                if (result.GetValue() == 0) {
                    if (copied) {
                        InvalidCapture("truncated record");
                    }
                    return false;
                }
                available_ = Bytes(buffer_).first(result.GetValue());
            }
            const auto count = std::min(out.size(), available_.size());
            std::memcpy(out.data(), available_.data(), count);
            out        = out.subspan(count);
            available_ = available_.subspan(count);
            copied     = true;
        }
        return true;
    }

    /**
     * @brief Read mandatory bytes within a capture header or block.
     * @param out Borrowed writable buffer.
     * @throws Error If the requested range is missing or unreadable.
     */
    void Require(std::span<std::uint8_t> out) {
        if (!Read(out)) {
            InvalidCapture("missing record data");
        }
    }

    /**
     * @brief Validate that an unrecognized block's data exists without allocating its full size.
     * @param count Byte count from the checked block header.
     * @throws Error If EOF or a read failure occurs before the skipped region ends.
     */
    void Skip(std::size_t count) {
        std::array<std::uint8_t, 4096> discard;
        while (count != 0) {
            const auto chunk = std::min(count, discard.size());
            Require(std::span(discard).first(chunk));
            count -= chunk;
        }
    }

private:

    /**
     * @brief File owner, read-ahead buffer and unread range within the buffer.
     */
    XOS::Common::File                   file_;
    std::array<std::uint8_t, 64 * 1024> buffer_;
    Bytes                               available_;
};

/**
 * @brief Interpret a fixed-width unsigned field after its containing region was validated.
 * @param bytes Borrowed range containing at least sizeof(Value) bytes.
 * @param little Whether the file or current section is little-endian.
 * @return Host-order numeric value.
 */
template <typename Value>
Value ReadField(Bytes bytes, bool little) {
    using namespace XOS::Common;
    return (little ? ReadLittleEndian<Value>(bytes) : ReadBigEndian<Value>(bytes)).value();
}

/**
 * @brief Round up a checked record field size to the next 32-bit boundary.
 * @param size Byte count bounded by the record limit.
 * @return Byte count including padding.
 */
constexpr std::size_t Pad(std::size_t size) noexcept {
    return (size + 3) & ~std::size_t{3};
}

/**
 * @brief Decode and append a packet while retaining file order across interfaces.
 * @param link Link type from the capture header or interface.
 * @param bytes Borrowed captured packet bytes.
 * @param wireSize Original packet length in bytes.
 * @param timestamp Packet time in microseconds.
 * @param append Sink for supported observations.
 */
void Emit(
    CaptureLink         link,
    Bytes               bytes,
    std::uint32_t       wireSize,
    microseconds        timestamp,
    const AppendPacket& append) {
    if (auto packet = DecodeCapturePacket(link, bytes, wireSize, timestamp)) {
        append(std::move(*packet));
    }
}

/**
 * @brief Parse the classic file header and its fixed-size record headers.
 * @param input Positioned immediately after the magic number.
 * @param magic First four file bytes interpreted as a big-endian word.
 * @param append Sink for supported observations.
 * @throws Error If the header or a record is unsupported, invalid or truncated.
 */
void ReadPcap(CaptureInput& input, std::uint32_t magic, const AppendPacket& append) {
    const bool little = magic == 0xD4C3B2A1 || magic == 0x4D3CB2A1;
    const bool nanos  = magic == 0xA1B23C4D || magic == 0x4D3CB2A1;
    if (!little && !nanos && magic != 0xA1B2C3D4) {
        InvalidCapture("unrecognized magic number");
    }

    std::array<std::uint8_t, 20> header;
    input.Require(header);
    const Bytes fields(header);
    if (ReadField<std::uint16_t>(fields, little) != 2 ||
        ReadField<std::uint16_t>(fields.subspan(2), little) != 4) {
        InvalidCapture("unsupported PCAP version");
    }
    const auto snapLength = ReadField<std::uint32_t>(fields.subspan(12), little);
    const auto link =
        static_cast<CaptureLink>(ReadField<std::uint32_t>(fields.subspan(16), little));
    if (snapLength == 0 || !SupportsCaptureLink(link)) {
        InvalidCapture("unsupported PCAP link type or snapshot length");
    }

    std::array<std::uint8_t, 16> record;
    std::vector<std::uint8_t>    data;
    while (input.Read(record)) {
        const Bytes recordFields(record);
        const auto  seconds  = ReadField<std::uint32_t>(recordFields, little);
        const auto  fraction = ReadField<std::uint32_t>(recordFields.subspan(4), little);
        const auto  captured = ReadField<std::uint32_t>(recordFields.subspan(8), little);
        const auto  wire     = ReadField<std::uint32_t>(recordFields.subspan(12), little);
        if (captured > wire || captured > snapLength || captured > kMaxCaptureRecord ||
            fraction >= (nanos ? 1'000'000'000U : 1'000'000U)) {
            InvalidCapture("invalid PCAP packet length or timestamp");
        }
        data.resize(captured);
        input.Require(data);
        const microseconds timestamp{
            static_cast<std::int64_t>(seconds) * 1'000'000 + (nanos ? fraction / 1000 : fraction)};
        Emit(link, data, wire, timestamp, append);
    }
}

/**
 * @brief Per-interface options referenced by PCAPNG packets in the same section.
 */
struct CaptureInterface {
    /**
     * @brief Link type and snapshot length in bytes. A zero limit means unlimited.
     */
    CaptureLink   link_;
    std::uint32_t snap_length_;

    /**
     * @brief Timestamp scale exponent and signed offset in seconds. Bit 7 selects base 2.
     */
    std::uint8_t resolution_ = 6;
    std::int64_t offset_     = 0;

    /**
     * @brief Convert capture ticks to the public timestamp without signed overflow.
     * @param ticks Unsigned timestamp in the interface's declared resolution.
     * @return Epoch microseconds, saturated if the timestamp is out of range.
     */
    [[nodiscard]] microseconds Timestamp(std::uint64_t ticks) const {
        if (offset_ == 0 && (resolution_ == 6 || resolution_ == 9)) {
            const auto count = resolution_ == 9 ? ticks / 1000 : ticks;
            if (count > static_cast<std::uint64_t>(microseconds::max().count())) {
                return microseconds::max();
            }
            return microseconds{static_cast<std::int64_t>(count)};
        }
        const auto exponent = static_cast<int>(resolution_ & 0x7F);
        const auto seconds  = (resolution_ & 0x80) != 0
                                  ? std::ldexp(static_cast<long double>(ticks), -exponent)
                                  : static_cast<long double>(ticks) / std::pow(10.0L, exponent);
        const auto count    = (seconds + static_cast<long double>(offset_)) * 1'000'000.0L;
        if (count >= static_cast<long double>(microseconds::max().count())) {
            return microseconds::max();
        }
        if (count <= static_cast<long double>(microseconds::min().count())) {
            return microseconds::min();
        }
        return microseconds{static_cast<std::int64_t>(std::round(count))};
    }
};

/**
 * @brief Parse an interface description and its timestamp options.
 * @param bytes Block body after removing the type, size and closing size fields.
 * @param little Byte order of the current section.
 * @return Interface settings used by subsequent packets.
 * @throws Error If the body or defined timestamp options are malformed.
 */
CaptureInterface ReadInterface(Bytes bytes, bool little) {
    if (bytes.size() < 8) {
        InvalidCapture("short PCAPNG interface block");
    }
    CaptureInterface interface{
        static_cast<CaptureLink>(ReadField<std::uint16_t>(bytes, little)),
        ReadField<std::uint32_t>(bytes.subspan(4), little)};
    bytes = bytes.subspan(8);
    while (!bytes.empty()) {
        if (bytes.size() < 4) {
            InvalidCapture("short PCAPNG interface option");
        }
        const auto code = ReadField<std::uint16_t>(bytes, little);
        const auto size = ReadField<std::uint16_t>(bytes.subspan(2), little);
        bytes           = bytes.subspan(4);
        if (Pad(size) > bytes.size() || (code == 0 && size != 0)) {
            InvalidCapture("invalid PCAPNG interface option size");
        }
        if (code == 0) {
            break;
        }
        if (code == 9) {
            if (size != 1) {
                InvalidCapture("invalid PCAPNG timestamp resolution");
            }
            interface.resolution_ = bytes[0];
        } else if (code == 14) {
            if (size != sizeof(std::int64_t)) {
                InvalidCapture("invalid PCAPNG timestamp offset");
            }
            interface.offset_ =
                std::bit_cast<std::int64_t>(ReadField<std::uint64_t>(bytes, little));
        }
        bytes = bytes.subspan(Pad(size));
    }
    return interface;
}

/**
 * @brief Parse enhanced and legacy packet blocks or the timestamp-free simple block.
 * @param type Recognized PCAPNG packet block type.
 * @param bytes Block body after removing the type, size and closing size fields.
 * @param little Byte order of the current section.
 * @param interfaces Interface descriptions in their original section order.
 * @param append Sink for supported observations.
 * @throws Error If the packet header, interface ID or byte count is invalid.
 */
void ReadPacketBlock(
    std::uint32_t                        type,
    Bytes                                bytes,
    bool                                 little,
    const std::vector<CaptureInterface>& interfaces,
    const AppendPacket&                  append) {
    if (type == kSimplePacketBlock) {
        if (bytes.size() < 4 || interfaces.empty()) {
            InvalidCapture("PCAPNG simple packet has no header or interface");
        }
        const auto& interface = interfaces.front();
        const auto  wire      = ReadField<std::uint32_t>(bytes, little);
        const auto  captured =
            interface.snap_length_ == 0 ? wire : std::min(wire, interface.snap_length_);
        if (captured > bytes.size() - 4 || Pad(captured) != bytes.size() - 4) {
            InvalidCapture("invalid PCAPNG simple packet length");
        }
        Emit(interface.link_, bytes.subspan(4, captured), wire, microseconds::zero(), append);
        return;
    }

    if (bytes.size() < 20) {
        InvalidCapture("short PCAPNG packet header");
    }
    const auto id = type == kLegacyPacketBlock ? ReadField<std::uint16_t>(bytes, little)
                                               : ReadField<std::uint32_t>(bytes, little);
    if (id >= interfaces.size()) {
        InvalidCapture("PCAPNG packet refers to an undefined interface");
    }
    const auto& interface = interfaces[id];
    const auto  high      = ReadField<std::uint32_t>(bytes.subspan(4), little);
    const auto  low       = ReadField<std::uint32_t>(bytes.subspan(8), little);
    const auto  captured  = ReadField<std::uint32_t>(bytes.subspan(12), little);
    const auto  wire      = ReadField<std::uint32_t>(bytes.subspan(16), little);
    if (captured > wire || captured > bytes.size() - 20 || Pad(captured) > bytes.size() - 20 ||
        (interface.snap_length_ != 0 && captured > interface.snap_length_)) {
        InvalidCapture("invalid PCAPNG captured packet length");
    }
    if (SupportsCaptureLink(interface.link_)) {
        const auto ticks = (std::uint64_t{high} << 32) | low;
        Emit(
            interface.link_, bytes.subspan(20, captured), wire, interface.Timestamp(ticks), append);
    }
}

/**
 * @brief Read PCAPNG sections and validate block framing before interpreting their contents.
 * @param input Positioned immediately after the first section header's type.
 * @param append Sink for supported observations.
 * @throws Error If the file is malformed or has no supported interface.
 */
void ReadPcapng(CaptureInput& input, const AppendPacket& append) {
    std::array<std::uint8_t, 4>   typeBytes{0x0A, 0x0D, 0x0D, 0x0A};
    std::array<std::uint8_t, 4>   sizeBytes;
    std::array<std::uint8_t, 4>   orderBytes;
    std::array<std::uint8_t, 4>   closingSize;
    std::vector<std::uint8_t>     data;
    std::vector<CaptureInterface> interfaces;
    bool                          little    = false;
    bool                          supported = false;
    do {
        input.Require(sizeBytes);
        const bool section = ReadField<std::uint32_t>(typeBytes, false) == kSectionBlock;
        if (section) {
            input.Require(orderBytes);
            const auto order = ReadField<std::uint32_t>(orderBytes, false);
            little           = order == 0x4D3C2B1A;
            if (!little && order != kByteOrderMagic) {
                InvalidCapture("invalid PCAPNG byte order");
            }
        }
        const auto type = ReadField<std::uint32_t>(typeBytes, little);
        const auto size = ReadField<std::uint32_t>(sizeBytes, little);
        if (size < (section ? 28U : 12U) || (size & 3U) != 0) {
            InvalidCapture("invalid PCAPNG block size");
        }
        const auto remaining = size - (section ? 16U : 12U);
        const bool packet    = type == kEnhancedPacketBlock || type == kLegacyPacketBlock ||
                            type == kSimplePacketBlock;
        if (section || packet || type == kInterfaceBlock) {
            if (remaining > kMaxCaptureRecord) {
                InvalidCapture("PCAPNG block exceeds size limit");
            }
            data.resize(remaining);
            input.Require(data);
        } else {
            input.Skip(remaining);
        }
        input.Require(closingSize);
        if (sizeBytes != closingSize) {
            InvalidCapture("PCAPNG block sizes disagree");
        }

        if (section) {
            if (ReadField<std::uint16_t>(data, little) != 1) {
                InvalidCapture("unsupported PCAPNG version");
            }
            interfaces.clear();
        } else if (type == kInterfaceBlock) {
            if (interfaces.size() == kMaxInterfaces) {
                InvalidCapture("too many PCAPNG interfaces");
            }
            const auto interface = ReadInterface(data, little);
            supported            = supported || SupportsCaptureLink(interface.link_);
            interfaces.push_back(interface);
        } else if (packet) {
            ReadPacketBlock(type, data, little, interfaces, append);
        }
    } while (input.Read(typeBytes));
    if (!supported) {
        InvalidCapture("no supported PCAPNG interface");
    }
}

}  // namespace

/**
 * @brief Open a native file path and select the parser from its first four bytes.
 * @param path Native path to a regular PCAP or PCAPNG file.
 * @param append Sink invoked synchronously for each decoded observation.
 * @throws Error If the file cannot be read or its format is invalid or unsupported.
 */
void ReadCaptureFile(const std::filesystem::path& path, const AppendPacket& append) {
    auto file = XOS::Common::File::Open(path);
    if (!file) {
        throw Error(ErrorKind::TRANSPORT, "Cannot open capture file: " + file.GetError().message());
    }
    CaptureInput                input(std::move(file.GetValue()));
    std::array<std::uint8_t, 4> magic;
    input.Require(magic);
    const auto type = ReadField<std::uint32_t>(magic, false);
    if (type == kSectionBlock) {
        ReadPcapng(input, append);
    } else {
        ReadPcap(input, type, append);
    }
}

}  // namespace Net::Detail
