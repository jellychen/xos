/**
 * @file dns-wire.cc
 * @brief Bounded encoding and parsing of DNS questions, A records and CNAMEs.
 */

#include "user/dns-wire.h"

#include "kernel/text.h"
#include "net/wire.h"

namespace XOS::MiniOS::User {
namespace {

using namespace Detail;

constexpr unsigned kHeaderBytes   = 12;
constexpr uint16_t kTypeAddress   = 1;
constexpr uint16_t kTypeAlias     = 5;
constexpr uint16_t kClassInternet = 1;

/**
 * @brief Normalizes ASCII letters in a case-insensitive DNS label.
 * @param byte Byte from a label.
 * @return Lowercase equivalent for ASCII uppercase letters.
 */
char Lower(uint8_t byte) noexcept {
    return static_cast<char>(byte >= 'A' && byte <= 'Z' ? byte + ('a' - 'A') : byte);
}

/**
 * @brief Reads one dotted name and consumes only its original encoding.
 * @param packet Entire DNS message for resolving compression offsets.
 * @param size Packet size.
 * @param position First name byte on input and first trailing field on success.
 * @param output Resulting dotted text with ASCII case folded.
 * @return True if the encoded name is bounded and compression terminates.
 */
bool DecodeName(
    const uint8_t* packet,
    size_t         size,
    size_t&        position,
    char (&output)[kDnsNameBytes]) noexcept {
    size_t   cursor = position;
    size_t   used   = 0;
    unsigned jumps  = 0;
    for (;;) {
        if (cursor >= size) {
            return false;
        }
        const uint8_t length = packet[cursor++];
        if (length == 0) {
            if (jumps == 0) {
                position = cursor;
            }
            output[used] = '\0';
            return true;
        }
        if ((length & 0xc0) == 0xc0) {
            if (cursor == size || jumps == 32) {
                return false;
            }
            const size_t target = (length & 0x3fu) << 8 | packet[cursor++];
            if (target < kHeaderBytes || target >= cursor - 2) {
                return false;
            }
            if (jumps++ == 0) {
                position = cursor;
            }
            cursor = target;
            continue;
        }

        const unsigned separator = used != 0;
        if (length > 63 || length > size - cursor || used + separator + length >= sizeof(output)) {
            return false;
        }
        if (separator != 0) {
            output[used++] = '.';
        }
        for (unsigned index = 0; index < length; ++index) {
            const uint8_t byte = packet[cursor++];
            if (byte <= ' ' || byte >= 127 || byte == '.') {
                return false;
            }
            output[used++] = Lower(byte);
        }
    }
}

/**
 * @brief Checks all answer bounds and collects records owned by one canonical name.
 * @param packet Entire DNS response.
 * @param size Packet size.
 * @param position Offset of the first answer record.
 * @param records Number of answers in the header.
 * @param canonical Owner whose records are requested.
 * @param addresses Memory for matching IPv4 records.
 * @param count Number of distinct addresses found.
 * @param alias Output canonical target of a matching CNAME, if any.
 * @return False when a record length or name encoding is invalid.
 */
bool ReadRecords(
    const uint8_t* packet,
    size_t         size,
    size_t         position,
    unsigned       records,
    const char*    canonical,
    uint32_t (&addresses)[kDnsAddresses],
    unsigned& count,
    char (&alias)[kDnsNameBytes]) noexcept {
    for (unsigned index = 0; index < records; ++index) {
        char owner[kDnsNameBytes];
        if (!DecodeName(packet, size, position, owner) || size - position < 10) {
            return false;
        }
        const uint16_t type        = ReadBe16(packet + position);
        const uint16_t recordClass = ReadBe16(packet + position + 2);
        const size_t   length      = ReadBe16(packet + position + 8);
        position += 10;
        if (length > size - position) {
            return false;
        }
        const size_t next = position + length;
        if (recordClass == kClassInternet && MatchesText(owner, canonical)) {
            if (type == kTypeAddress && length == 4) {
                const uint32_t address   = ReadBe32(packet + position);
                bool           duplicate = false;
                for (unsigned earlier = 0; earlier < count; ++earlier) {
                    duplicate |= addresses[earlier] == address;
                }
                if (!duplicate && count < kDnsAddresses) {
                    addresses[count++] = address;
                }
            } else if (type == kTypeAlias && alias[0] == '\0') {
                if (!DecodeName(packet, size, position, alias) || position != next) {
                    return false;
                }
            }
        }
        position = next;
    }
    return true;
}

}  // namespace

/**
 * @brief Serializes a question directly into the provided buffer.
 * @param name Input hostname.
 * @param id Packet query identifier.
 * @param packet Output DNS message.
 * @param canonical Lowercase name with an optional trailing dot removed.
 * @return Valid bytes in packet, or zero.
 */
size_t EncodeDnsQuery(
    const char* name,
    uint16_t    id,
    uint8_t (&packet)[272],
    char (&canonical)[kDnsNameBytes]) noexcept {
    WriteBe16(packet, id);
    WriteBe16(packet + 2, 0x0100);
    WriteBe16(packet + 4, 1);
    for (unsigned index = 6; index < kHeaderBytes; ++index) {
        packet[index] = 0;
    }

    size_t wire       = kHeaderBytes;
    size_t nameLength = 0;
    while (*name != '\0') {
        const size_t label  = wire++;
        unsigned     length = 0;
        while (*name != '\0' && *name != '.') {
            const char letter = Lower(static_cast<uint8_t>(*name++));
            const bool alnum = (letter >= 'a' && letter <= 'z') || (letter >= '0' && letter <= '9');
            if ((!alnum && letter != '-' && letter != '_') || length == 63 ||
                nameLength == sizeof(canonical) - 1) {
                return 0;
            }
            canonical[nameLength++] = letter;
            packet[wire++]          = static_cast<uint8_t>(letter);
            ++length;
        }
        if (length == 0) {
            return 0;
        }
        packet[label] = static_cast<uint8_t>(length);
        if (*name == '.' && *++name != '\0') {
            if (nameLength == sizeof(canonical) - 1) {
                return 0;
            }
            canonical[nameLength++] = '.';
        }
    }
    if (nameLength == 0) {
        return 0;
    }
    canonical[nameLength] = '\0';
    packet[wire++]        = 0;
    WriteBe16(packet + wire, kTypeAddress);
    WriteBe16(packet + wire + 2, kClassInternet);
    return wire + 4;
}

/**
 * @brief Matches a response by ID, question and type before interpreting its result.
 * @param packet Received bytes.
 * @param size Byte length of the response.
 * @param id Expected query identifier.
 * @param canonical Expected question name.
 * @param addresses Host-order address results.
 * @param count Output address count.
 * @return Validated answer, empty/error response or IGNORE.
 */
DnsResult ParseDnsAnswer(
    const uint8_t* packet,
    size_t         size,
    uint16_t       id,
    const char*    canonical,
    uint32_t (&addresses)[kDnsAddresses],
    unsigned& count) noexcept {
    count = 0;
    if (size < kHeaderBytes || ReadBe16(packet) != id ||
        (ReadBe16(packet + 2) & 0xf800) != 0x8000 || ReadBe16(packet + 4) != 1) {
        return DnsResult::IGNORE;
    }

    size_t position = kHeaderBytes;
    char   owner[kDnsNameBytes];
    if (!DecodeName(packet, size, position, owner) || !MatchesText(owner, canonical) ||
        size - position < 4 || ReadBe16(packet + position) != kTypeAddress ||
        ReadBe16(packet + position + 2) != kClassInternet) {
        return DnsResult::IGNORE;
    }
    const uint16_t flags = ReadBe16(packet + 2);
    if ((flags & 0x0200) != 0) {
        return DnsResult::TRUNCATED;
    }
    if ((flags & 15u) != 0) {
        return (flags & 15u) == 3 ? DnsResult::NO_NAME : DnsResult::FAILURE;
    }

    position += 4;
    const unsigned records = ReadBe16(packet + 6);
    for (unsigned aliases = 0; aliases < 8; ++aliases) {
        char alias[kDnsNameBytes]{};
        if (!ReadRecords(packet, size, position, records, owner, addresses, count, alias)) {
            return DnsResult::IGNORE;
        }
        if (count != 0) {
            return DnsResult::ANSWER;
        }
        if (alias[0] == '\0') {
            return DnsResult::NO_ADDRESS;
        }
        CopyText(owner, alias);
    }
    return DnsResult::IGNORE;
}

}  // namespace XOS::MiniOS::User
