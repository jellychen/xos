/**
 * @file dns-wire.cc
 * @brief Bounds-checked original implementation of the LanHello DNS-SD wire format.
 */

#include "dns-wire.h"
#include "common/strings/ascii.h"
#include "common/strings/utf8.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace XOS::LanHello::Detail {
namespace {

/**
 * @brief LanHello service name and DNS header length.
 */
constexpr std::string_view kServiceSuffix = "._lanhello._tcp.local";
constexpr std::string_view kService       = kServiceSuffix.substr(1);
constexpr std::string_view kHostPrefix    = "lanhello-";
constexpr std::string_view kHostSuffix    = ".local";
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
     * @brief Whether the record has the mDNS cache-flush flag.
     */
    bool flush_ = false;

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
    // Use the same escaped label representation as ReadName for follow-up questions.
    auto label = packet.size();
    packet.push_back(0);
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (name[i] == '.' && i + 1 < name.size()) {
            packet[label] = static_cast<char>(packet.size() - label - 1);
            label         = packet.size();
            packet.push_back(0);
            continue;
        }
        if (name[i] == '\\' && i + 1 < name.size()) {
            ++i;
        }
        packet.push_back(name[i]);
    }
    packet[label] = static_cast<char>(packet.size() - label - 1);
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
    std::size_t expanded = 1;  // The root terminator counts in the 255-byte wire limit.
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
        if (length > 63 || length > limit - cursor || expanded + 1 + length > 255) {
            return std::nullopt;
        }
        expanded += 1 + length;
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
    auto name = std::string(kHostPrefix);
    name.append(id).append(kHostSuffix);
    return name;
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
 * @brief Decode questions and deliver the internet-class ones.
 * @param packet Message with a complete DNS header.
 * @param offset Offset updated to the end of the question section.
 * @param visit Consumer of each decoded owner and resource type.
 * @return False for malformed input.
 */
template <typename Visitor>
bool ReadQuestions(std::string_view packet, std::size_t& offset, const Visitor& visit) {
    const auto count = Number(packet, 4);
    for (unsigned i = 0; i < count; ++i) {
        const auto name = ReadName(packet, offset, packet.size());
        if (!name || packet.size() - offset < 4) {
            return false;
        }
        const auto type     = Number(packet, offset);
        const auto dnsClass = Number(packet, offset + 2) & ~kFlush;
        offset += 4;
        if (dnsClass == kInternet || dnsClass == kAny) {
            visit(*name, type);
        }
    }
    return true;
}

/**
 * @brief Read the optional UTF-8 display name from TXT character strings.
 * @param packet Complete DNS message.
 * @param record TXT record with validated data bounds.
 * @return Borrowed display name or an empty view.
 */
std::string_view DisplayName(std::string_view packet, const Record& record) {
    for (auto cursor = record.first_; cursor < record.end_;) {
        const auto length = Byte(packet, cursor++);
        if (length > record.end_ - cursor) {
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
 * @brief Normalize one relevant wire record for caching beyond this packet.
 * @param packet Full response containing any compressed names.
 * @param record Structurally validated record.
 * @param scope Local IPv6 zone.
 * @return A relevant record, or an empty result when the payload cannot be used.
 */
std::optional<DnsRecord> DecodeRecord(std::string_view packet, Record&& record, unsigned scope) {
    const auto length = record.end_ - record.first_;
    DnsRecord  result{
        static_cast<DnsType>(record.type_),
        std::move(record.owner_),
         {},
        record.ttl_,
        0,
        record.flush_};
    if (record.type_ == kPtr && result.owner_ == kService) {
        auto offset = record.first_;
        auto target = ReadName(packet, offset, record.end_);
        if (!target || offset != record.end_ || ReadInstanceId(*target).empty()) {
            return std::nullopt;
        }
        result.value_ = std::move(*target);
    } else if (record.type_ == kSrv && length >= 7 && !ReadInstanceId(result.owner_).empty()) {
        auto offset  = record.first_ + 6;
        auto target  = ReadName(packet, offset, record.end_);
        result.port_ = static_cast<std::uint16_t>(Number(packet, record.first_ + 4));
        if (!target || !target->ends_with(".local") || offset != record.end_ || result.port_ == 0) {
            return std::nullopt;
        }
        result.value_ = std::move(*target);
    } else if (record.type_ == kTxt && !ReadInstanceId(result.owner_).empty()) {
        result.value_ = DisplayName(packet, record);
    } else if (
        result.owner_.ends_with(".local") &&
        ((record.type_ == kA && length == 4) || (record.type_ == kAaaa && length == 16))) {
        result.value_ = FormatAddress(packet.substr(record.first_, length), scope);
        if (result.value_.empty()) {
            return std::nullopt;
        }
    } else {
        return std::nullopt;
    }
    return result;
}

/**
 * @brief Validate and collect records across answer, authority and additional sections.
 * @param packet Complete DNS message.
 * @param offset Start of the answer section.
 * @param scope Receiver-local IPv6 zone.
 * @return Decoded records, or an empty list for malformed datagrams.
 */
std::vector<DnsRecord> ReadRecords(std::string_view packet, std::size_t offset, unsigned scope) {
    const auto count = Number(packet, 6) + Number(packet, 8) + Number(packet, 10);
    if (count > (packet.size() - offset) / 11) {
        return {};
    }
    std::vector<DnsRecord> records;
    for (unsigned i = 0; i < count; ++i) {
        auto owner = ReadName(packet, offset, packet.size());
        if (!owner || packet.size() - offset < 10) {
            return {};
        }
        const auto type     = Number(packet, offset);
        const auto dnsClass = Number(packet, offset + 2);
        const auto ttl      = static_cast<std::uint32_t>(Number(packet, offset + 4)) << 16 |
                         Number(packet, offset + 6);
        const auto length = Number(packet, offset + 8);
        offset += 10;
        if (length > packet.size() - offset) {
            return {};
        }
        if ((dnsClass & ~kFlush) == kInternet &&
            (type == kPtr || type == kSrv || type == kTxt || type == kA || type == kAaaa)) {
            if (auto decoded = DecodeRecord(
                    packet,
                    {std::move(*owner),
                     type,
                     ttl,
                     (dnsClass & kFlush) != 0,
                     offset,
                     offset + length},
                    scope)) {
                if (records.empty()) {
                    records.reserve(std::min(count, 8u));
                }
                records.push_back(std::move(*decoded));
            }
        }
        offset += length;
    }
    return records;
}

}  // namespace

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
 * @brief Build a standard multicast PTR query.
 * @return Packet with one question.
 */
std::string MakeQuery() {
    return MakeQuery(kService, DnsType::PTR);
}

/**
 * @brief Build a follow-up question using an escaped DNS name decoded from the wire.
 * @param name Owner of the requested resource.
 * @param type Resource type.
 * @return Packet with one multicast question.
 */
std::string MakeQuery(std::string_view name, DnsType type) {
    std::string packet(kHeaderBytes, '\0');
    packet[5] = 1;
    WriteName(packet, name);
    WriteNumber(packet, static_cast<unsigned>(type));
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
    return ReadPublicationQuestions(packet).Matches(device.id_);
}

/**
 * @brief Match one published device against the decoded query.
 * @param id Local identifier.
 * @return True for a browse or an explicitly named target.
 */
bool PublicationQuestions::Matches(std::string_view id) const noexcept {
    return browse_all_ || std::find(ids_.begin(), ids_.end(), id) != ids_.end();
}

/**
 * @brief Identify the publications requested by a multicast query.
 * @param packet Received DNS query.
 * @return The broadcast browse flag and direct targets, if the question section is valid.
 */
PublicationQuestions ReadPublicationQuestions(std::string_view packet) {
    if (packet.size() < kHeaderBytes || (Number(packet, 2) & 0xf800) != 0) {
        return {};
    }
    PublicationQuestions questions;
    std::size_t          offset = kHeaderBytes;
    const auto           visit  = [&](std::string_view name, unsigned type) {
        if (questions.browse_all_) {
            return;
        }
        if (name == kService && (type == kPtr || type == kAny)) {
            questions.browse_all_ = true;
            return;
        }
        if ((type == kSrv || type == kTxt || type == kAny) && name.ends_with(kServiceSuffix)) {
            if (auto id = ReadInstanceId(name); !id.empty()) {
                questions.ids_.push_back(std::move(id));
            }
        } else if (
            (type == kA || type == kAaaa || type == kAny) && name.starts_with(kHostPrefix) &&
            name.ends_with(kHostSuffix)) {
            name.remove_prefix(kHostPrefix.size());
            name.remove_suffix(kHostSuffix.size());
            questions.ids_.emplace_back(name);
        }
    };
    if (!ReadQuestions(packet, offset, visit)) {
        return {};
    }
    return questions;
}

/**
 * @brief Decode relevant records from an authoritative successful response.
 * @param packet Received datagram.
 * @param scope Local interface index for IPv6 link-local addresses.
 * @return Owned records safe to keep after the next receive.
 */
std::vector<DnsRecord> ReadResponse(std::string_view packet, unsigned scope) {
    if (packet.size() < kHeaderBytes || (Number(packet, 2) & 0xff8f) != 0x8400) {
        return {};
    }
    std::size_t offset = kHeaderBytes;
    if (!ReadQuestions(packet, offset, [](std::string_view, unsigned) {})) {
        return {};
    }
    return ReadRecords(packet, offset, scope);
}

}  // namespace XOS::LanHello::Detail
