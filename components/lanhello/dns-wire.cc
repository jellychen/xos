/**
 * @file dns-wire.cc
 * @brief Bounds-checked original implementation of the LanHello DNS-SD wire format.
 */

#include "dns-wire.h"
#include <common/strings/ascii.h>
#include <common/strings/utf8.h>

#include <algorithm>
#include <optional>

namespace XOS::LanHello::Detail {
namespace {

/**
 * @brief LanHello service name and DNS header length.
 */
constexpr std::string_view kServiceSuffix = "._lanhello._tcp.local";
constexpr std::string_view kService       = kServiceSuffix.substr(1);
constexpr std::size_t      kHeaderBytes   = 12;

/**
 * @brief Internet class and the mDNS cache-flush flag.
 */
constexpr unsigned kInternet = 1;
constexpr unsigned kFlush    = 0x8000;

/**
 * @brief Record types used by LanHello.
 */
constexpr unsigned kA    = 1;
constexpr unsigned kPtr  = 12;
constexpr unsigned kTxt  = 16;
constexpr unsigned kAaaa = 28;
constexpr unsigned kSrv  = 33;
constexpr unsigned kAny  = 255;

/**
 * @brief A decoded internet resource record, borrowing its RDATA from the packet.
 */
struct Record {
    /**
     * @brief Decoded lower-case owner name.
     */
    std::string owner_;

    /**
     * @brief DNS type code.
     */
    unsigned type_ = 0;

    /**
     * @brief Record lifetime in seconds.
     */
    std::uint32_t ttl_ = 0;

    /**
     * @brief RDATA range so compressed names can refer to the enclosing packet.
     */
    std::size_t first_ = 0;
    std::size_t end_   = 0;
};

/**
 * @brief Read one byte with unsigned arithmetic.
 * @param packet DNS message containing the byte.
 * @param offset Valid byte offset.
 * @return Byte as an unsigned integer.
 */
unsigned Byte(std::string_view packet, std::size_t offset) noexcept {
    return static_cast<unsigned char>(packet[offset]);
}

/**
 * @brief Read a network-order 16-bit DNS field.
 * @param packet DNS message containing the field.
 * @param offset Start of the two validated bytes.
 * @return Host-order integer.
 */
unsigned Number(std::string_view packet, std::size_t offset) noexcept {
    return (Byte(packet, offset) << 8) | Byte(packet, offset + 1);
}

/**
 * @brief Append a network-order DNS field.
 * @param packet Packet to extend.
 * @param value Unsigned value representable in sixteen bits.
 */
void WriteNumber(std::string& packet, unsigned value) {
    packet.push_back(static_cast<char>(value >> 8));
    packet.push_back(static_cast<char>(value & 0xff));
}

/**
 * @brief Append a DNS name composed of valid labels.
 * @param packet Packet to extend.
 * @param name Period-delimited DNS name without a trailing period.
 */
void WriteName(std::string& packet, std::string_view name) {
    while (!name.empty()) {
        const auto dot   = name.find('.');
        const auto label = name.substr(0, dot);
        packet.push_back(static_cast<char>(label.size()));
        packet.append(label);
        name.remove_prefix(dot == name.npos ? name.size() : dot + 1);
    }
    packet.push_back(0);
}

/**
 * @brief Decode a name, following only backward RFC 1035 compression pointers.
 * @param packet Full DNS message.
 * @param offset Start of the name, updated past its encoded bytes on success.
 * @param limit End of the original field, exclusive.
 * @return Lowercase name with dots between labels, or empty optional on malformed data.
 */
std::optional<std::string>
ReadName(std::string_view packet, std::size_t& offset, std::size_t limit) {
    std::string name;
    auto        cursor   = offset;
    bool        jumped   = false;
    unsigned    pointers = 0;
    while (cursor < limit) {
        const auto length = Byte(packet, cursor++);
        if (length == 0) {
            if (!jumped) {
                offset = cursor;
            }
            return name;
        }
        if ((length & 0xc0) == 0xc0) {
            if (cursor == limit || ++pointers > 32) {
                return std::nullopt;
            }
            const auto target = ((length & 0x3f) << 8) | Byte(packet, cursor);
            if (target < kHeaderBytes || target >= cursor - 1) {
                return std::nullopt;
            }
            if (!jumped) {
                offset = cursor + 1;
                jumped = true;
            }
            // Referenced labels must end before the pointer that refers to them.
            limit  = cursor - 1;
            cursor = target;
            continue;
        }
        if (length > 63 || length > limit - cursor || name.size() + length >= 254) {
            return std::nullopt;
        }
        if (!name.empty()) {
            name.push_back('.');
        }
        for (unsigned i = 0; i < length; ++i) {
            const auto value = packet[cursor++];
            // Preserve label boundaries even when an unrelated name has literal dots.
            if (value == '.' || value == '\\' || value == '\0') {
                name.push_back('\\');
            }
            name.push_back(Common::LowerAscii(value));
        }
        if (name.size() > 253) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

/**
 * @brief Construct the owner name used by the advertisement's SRV and TXT records.
 * @param id Generated DNS-SD instance label.
 * @return Qualified instance name.
 */
std::string InstanceName(std::string_view id) {
    return std::string(id) + "." + std::string(kService);
}

/**
 * @brief Construct the target for the announcement's address record.
 * @param id Generated DNS-SD instance label.
 * @return Qualified link-local host name.
 */
std::string HostName(std::string_view id) {
    return "lanhello-" + std::string(id) + ".local";
}

/**
 * @brief Append a resource record with a fixed class and lifetime.
 * @param packet Message to extend.
 * @param owner Fully qualified record name without a trailing dot.
 * @param type DNS type code.
 * @param dnsClass DNS class including optional mDNS cache-flush.
 * @param ttl Lifetime in seconds for these record types.
 * @param data Encoded record data.
 */
void WriteRecord(
    std::string&     packet,
    std::string_view owner,
    unsigned         type,
    unsigned         dnsClass,
    unsigned         ttl,
    std::string_view data) {
    WriteName(packet, owner);
    WriteNumber(packet, type);
    WriteNumber(packet, dnsClass);
    WriteNumber(packet, 0);
    WriteNumber(packet, ttl);
    WriteNumber(packet, static_cast<unsigned>(data.size()));
    packet.append(data);
}

/**
 * @brief Decode questions to locate the first record and optionally look for a match.
 * @param packet Message with a complete DNS header.
 * @param offset Offset updated to the end of the question section.
 * @param instanceName Owner of this advertisement's instance records, or empty to skip matching.
 * @param hostName Owner of this advertisement's address records, or empty to skip matching.
 * @return Whether a question matches, or empty optional for malformed input.
 */
std::optional<bool> ReadQuestions(
    std::string_view packet,
    std::size_t&     offset,
    std::string_view instanceName,
    std::string_view hostName) {
    const auto count   = Number(packet, 4);
    bool       matched = false;
    for (unsigned i = 0; i < count; ++i) {
        const auto name = ReadName(packet, offset, packet.size());
        if (!name || packet.size() - offset < 4) {
            return std::nullopt;
        }
        const auto type     = Number(packet, offset);
        const auto dnsClass = Number(packet, offset + 2) & ~kFlush;
        offset += 4;
        if (dnsClass == kInternet || dnsClass == kAny) {
            matched |= (*name == kService && (type == kPtr || type == kAny)) ||
                       (*name == instanceName && (type == kSrv || type == kTxt || type == kAny)) ||
                       (*name == hostName && (type == kA || type == kAaaa || type == kAny));
        }
    }
    return matched;
}

/**
 * @brief Validate and collect records across answer, authority and additional sections.
 * @param packet Complete DNS message.
 * @param offset Start of the answer section.
 * @return Relevant records or empty optional if an encoded field is malformed.
 */
std::optional<std::vector<Record>> ReadRecords(std::string_view packet, std::size_t offset) {
    const auto count = Number(packet, 6) + Number(packet, 8) + Number(packet, 10);
    if (count > (packet.size() - offset) / 11) {
        return std::nullopt;
    }
    std::vector<Record> records;
    for (unsigned i = 0; i < count; ++i) {
        auto owner = ReadName(packet, offset, packet.size());
        if (!owner || packet.size() - offset < 10) {
            return std::nullopt;
        }
        const auto type     = Number(packet, offset);
        const auto dnsClass = Number(packet, offset + 2) & ~kFlush;
        const auto ttl      = static_cast<std::uint32_t>(Number(packet, offset + 4)) << 16 |
                         Number(packet, offset + 6);
        const auto length = Number(packet, offset + 8);
        offset += 10;
        if (length > packet.size() - offset) {
            return std::nullopt;
        }
        if (dnsClass == kInternet &&
            (type == kPtr || type == kSrv || type == kTxt || type == kA || type == kAaaa)) {
            records.push_back({std::move(*owner), type, ttl, offset, offset + length});
        }
        offset += length;
    }
    return records;
}

/**
 * @brief Find a record with the given owner name and type.
 * @param records Parsed resource records.
 * @param owner DNS owner name.
 * @param type Type code to find.
 * @return Borrowed record, or nullptr when absent.
 */
const Record*
FindRecord(const std::vector<Record>& records, std::string_view owner, unsigned type) {
    const auto found = std::find_if(records.begin(), records.end(), [&](const Record& record) {
        return record.owner_ == owner && record.type_ == type;
    });
    return found == records.end() ? nullptr : &*found;
}

/**
 * @brief Read the optional UTF-8 display name from TXT character strings.
 * @param packet Complete DNS message.
 * @param record TXT record, or nullptr when absent.
 * @return Borrowed display name or an empty view.
 */
std::string_view DisplayName(std::string_view packet, const Record* record) {
    if (!record) {
        return {};
    }
    for (auto cursor = record->first_; cursor < record->end_;) {
        const auto length = Byte(packet, cursor++);
        if (length > record->end_ - cursor) {
            return {};
        }
        const auto field = packet.substr(cursor, length);
        if (field.starts_with("name=") && field.size() > 5 && field.size() <= 68 &&
            field.find('\0') == field.npos && Common::IsValidUtf8(field.substr(5))) {
            return field.substr(5);
        }
        cursor += length;
    }
    return {};
}

/**
 * @brief Recover the single instance label from a normalized, escaped DNS-SD name.
 * @param name Qualified name from ReadName.
 * @return Decoded case-folded instance identifier, or empty for an invalid name.
 */
std::string ReadInstanceId(std::string_view name) {
    if (!name.ends_with(kServiceSuffix)) {
        return {};
    }
    name.remove_suffix(kServiceSuffix.size());

    std::string id;
    id.reserve(name.size());
    for (std::size_t cursor = 0; cursor < name.size(); ++cursor) {
        auto value = name[cursor];
        if (value == '.') {
            // Only an escaped period can belong to the instance label itself.
            return {};
        }
        if (value == '\\') {
            if (++cursor == name.size()) {
                return {};
            }
            value = name[cursor];
        }
        const auto byte = static_cast<unsigned char>(value);
        if (byte < 0x20 || byte == 0x7f) {
            return {};
        }
        id.push_back(value);
    }
    return Common::IsValidUtf8(id) ? std::move(id) : std::string{};
}

/**
 * @brief Resolve a LanHello PTR record using SRV, TXT and addresses in the same packet.
 * @param packet Complete DNS message.
 * @param records Parsed records from that message.
 * @param pointer PTR pointing at a LanHello instance.
 * @param scope IPv6 link-local zone of the sender.
 * @return Complete device or empty optional if required records are absent or invalid.
 */
std::optional<Device> Resolve(
    std::string_view           packet,
    const std::vector<Record>& records,
    const Record&              pointer,
    unsigned                   scope) {
    auto       offset   = pointer.first_;
    const auto instance = ReadName(packet, offset, pointer.end_);
    if (!instance || offset != pointer.end_) {
        return std::nullopt;
    }
    auto id = ReadInstanceId(*instance);
    if (id.empty()) {
        return std::nullopt;
    }
    const auto* service = FindRecord(records, *instance, kSrv);
    if (!service || service->end_ - service->first_ < 7) {
        return std::nullopt;
    }
    offset          = service->first_ + 6;
    const auto host = ReadName(packet, offset, service->end_);
    const auto port = Number(packet, service->first_ + 4);
    if (!host || host->empty() || offset != service->end_ || port == 0) {
        return std::nullopt;
    }
    Device device;
    device.id_         = std::move(id);
    const auto display = DisplayName(packet, FindRecord(records, *instance, kTxt));
    device.name_       = display.empty() ? device.id_ : std::string(display);
    device.port_ = pointer.ttl_ == 0 || service->ttl_ == 0 ? 0 : static_cast<std::uint16_t>(port);
    for (const auto& address : records) {
        const auto length = address.end_ - address.first_;
        if (address.owner_ != *host ||
            !((address.type_ == kA && length == 4) || (address.type_ == kAaaa && length == 16)) ||
            (device.port_ != 0 && address.ttl_ == 0)) {
            continue;
        }
        auto text = FormatAddress(packet.substr(address.first_, length), scope);
        if (!text.empty()) {
            device.addresses_.push_back(std::move(text));
        }
    }
    if (device.addresses_.empty()) {
        return std::nullopt;
    }
    return device;
}

}  // namespace

/**
 * @brief Build a standard multicast PTR query.
 * @return Packet with one question.
 */
std::string MakeQuery() {
    std::string packet(kHeaderBytes, '\0');
    packet[5] = 1;
    WriteName(packet, kService);
    WriteNumber(packet, kPtr);
    WriteNumber(packet, kInternet);
    return packet;
}

/**
 * @brief Build a service bundle with the address specific to the outgoing link.
 * @param device Published instance and TCP endpoint.
 * @param link Interface that will carry the records.
 * @param goodbye Whether to withdraw the record bundle with zero TTLs.
 * @return Authoritative mDNS response packet.
 */
std::string MakeAnswer(const Device& device, const Interface& link, bool goodbye) {
    std::string packet(kHeaderBytes, '\0');
    packet.reserve(512);
    packet[2]               = static_cast<char>(0x84);
    packet[7]               = 1;
    packet[11]              = 3;
    const auto     instance = InstanceName(device.id_);
    const auto     host     = HostName(device.id_);
    const unsigned ttl      = goodbye ? 0 : 120;
    std::string    data;
    WriteName(data, instance);
    WriteRecord(packet, kService, kPtr, kInternet, ttl, data);
    data.assign(4, '\0');
    WriteNumber(data, device.port_);
    WriteName(data, host);
    WriteRecord(packet, instance, kSrv, kInternet | kFlush, ttl, data);
    data.assign(1, static_cast<char>(5 + device.name_.size()));
    data.append("name=").append(device.name_);
    WriteRecord(packet, instance, kTxt, kInternet | kFlush, ttl, data);
    if (link.address_.ss_family == AF_INET) {
        const auto& address = reinterpret_cast<const sockaddr_in&>(link.address_).sin_addr;
        WriteRecord(
            packet,
            host,
            kA,
            kInternet | kFlush,
            ttl,
            {reinterpret_cast<const char*>(&address), 4});
    } else {
        const auto& address = reinterpret_cast<const sockaddr_in6&>(link.address_).sin6_addr;
        WriteRecord(
            packet,
            host,
            kAaaa,
            kInternet | kFlush,
            ttl,
            {reinterpret_cast<const char*>(&address), 16});
    }
    return packet;
}

/**
 * @brief Recognize questions associated with this publication.
 * @param packet Received datagram.
 * @param device Published identity.
 * @return True if an answer should be scheduled.
 */
bool WantsAnswer(std::string_view packet, const Device& device) {
    if (packet.size() < kHeaderBytes || (Number(packet, 2) & 0xf800) != 0) {
        return false;
    }
    std::size_t offset = kHeaderBytes;
    return ReadQuestions(packet, offset, InstanceName(device.id_), HostName(device.id_))
        .value_or(false);
}

/**
 * @brief Decode complete service bundles from an authoritative successful response.
 * @param packet Received datagram.
 * @param scope Local interface index for IPv6 link-local addresses.
 * @return Devices or withdrawals present in the packet.
 */
std::vector<Device> ReadAnswer(std::string_view packet, unsigned scope) {
    if (packet.size() < kHeaderBytes || (Number(packet, 2) & 0xff8f) != 0x8400) {
        return {};
    }
    std::size_t offset = kHeaderBytes;
    if (!ReadQuestions(packet, offset, {}, {})) {
        return {};
    }
    const auto records = ReadRecords(packet, offset);
    if (!records) {
        return {};
    }
    std::vector<Device> devices;
    for (const auto& record : *records) {
        if (record.type_ == kPtr && record.owner_ == kService) {
            if (auto device = Resolve(packet, *records, record, scope)) {
                devices.push_back(std::move(*device));
            }
        }
    }
    return devices;
}

}  // namespace XOS::LanHello::Detail
