/**
 * @file dns-wire.cc
 * @brief Reads DNS questions and writes limited, nonrecursive DNS answers.
 */

#include "dns-wire.h"

#include <algorithm>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief DNS fixed header size.
 */
constexpr std::size_t kHeaderSize = 12;
/**
 * @brief Server UDP ceiling, avoiding IPv6 fragmentation.
 */
constexpr std::size_t kUdpLimit = 1232;
/**
 * @brief Wire size of an empty OPT record.
 */
constexpr std::size_t kOptSize = 11;

/**
 * @brief Add a label to the absolute presentation name.
 * @param name Output name.
 * @param label Borrowed wire label.
 */
void AppendLabel(std::string& name, std::string_view label) {
    // Use decimal escapes for bytes that would otherwise be ambiguous.
    for (const unsigned char byte : label) {
        if (byte <= 32 || byte >= 127 || byte == '.' || byte == '\\') {
            name.push_back('\\');
            name.push_back(static_cast<char>('0' + byte / 100));
            name.push_back(static_cast<char>('0' + (byte / 10) % 10));
            name.push_back(static_cast<char>('0' + byte % 10));
        } else {
            name.push_back(static_cast<char>(byte >= 'A' && byte <= 'Z' ? byte + 32 : byte));
        }
    }
    name.push_back('.');
}

/**
 * @brief Read a wire name or skip an additional record's compressed owner.
 * @param input Borrowed DNS packet.
 * @param offset In/out cursor, advanced over the encoded name.
 * @param name Output name for the question. Null allows backward compression pointers.
 * @return True when a complete name fits within the packet.
 */
bool ReadName(std::string_view input, std::size_t& offset, std::string* name) {
    const auto start = offset;
    while (offset < input.size() && offset - start < 255) {
        const auto count = static_cast<unsigned char>(input[offset++]);
        if (count == 0) {
            if (name != nullptr && name->empty()) {
                name->push_back('.');
            }
            return true;
        }
        if ((count & 0xc0U) == 0xc0U && name == nullptr && offset < input.size()) {
            const auto pointer =
                ((count & 63U) << 8U) | static_cast<unsigned char>(input[offset++]);
            return pointer >= kHeaderSize && pointer < offset - 2;
        }
        if (count > 63 || count > input.size() - offset) {
            return false;
        }
        if (name != nullptr) {
            AppendLabel(*name, input.substr(offset, count));
        }
        offset += count;
    }
    return false;
}

/**
 * @brief Read additional records and validate the OPT envelope when present.
 * @param input Borrowed DNS packet.
 * @param offset Offset after the question.
 * @param count Number of additional resource records.
 * @param edns Receives the advertised UDP payload size, or zero without OPT.
 * @param version Receives the EDNS version.
 * @return True when all records fit and exactly consume the packet.
 */
bool ReadAdditional(
    std::string_view input,
    std::size_t      offset,
    unsigned         count,
    std::size_t&     edns,
    unsigned&        version) {
    for (unsigned index = 0; index < count; ++index) {
        const auto owner = offset;
        if (!ReadName(input, offset, nullptr) || input.size() - offset < 10) {
            return false;
        }
        const auto type   = ReadDns16(input, offset);
        const auto length = ReadDns16(input, offset + 8);
        if (length > input.size() - offset - 10) {
            return false;
        }
        if (type == 41) {
            if (edns != 0 || input[owner] != '\0') {
                return false;
            }
            edns               = std::max<std::size_t>(512, ReadDns16(input, offset + 2));
            version            = static_cast<unsigned char>(input[offset + 5]);
            std::size_t option = offset + 10;
            const auto  end    = option + length;
            while (option < end) {
                if (end - option < 4 || ReadDns16(input, option + 2) > end - option - 4) {
                    return false;
                }
                option += 4 + ReadDns16(input, option + 2);
            }
        }
        offset += 10 + length;
    }
    return offset == input.size();
}

/**
 * @brief Set a fixed two-byte response field.
 * @param output DNS response header.
 * @param offset Offset of the field.
 * @param value Host-order field value.
 */
void SetField(std::string& output, std::size_t offset, std::uint16_t value) {
    output[offset]     = static_cast<char>(value >> 8U);
    output[offset + 1] = static_cast<char>(value & 255U);
}

}  // namespace

/**
 * @brief Decode one big-endian 16-bit field from validated bounds.
 * @param bytes Borrowed wire data.
 * @param offset First byte offset.
 * @return Host-order field.
 */
std::uint16_t ReadDns16(std::string_view bytes, std::size_t offset) noexcept {
    return static_cast<std::uint16_t>(
        (static_cast<unsigned char>(bytes[offset]) << 8U) |
        static_cast<unsigned char>(bytes[offset + 1]));
}

/**
 * @brief Append an unsigned DNS wire field.
 * @param bytes Wire data to extend.
 * @param value Host-order field.
 */
void AppendDns16(std::string& bytes, std::uint16_t value) {
    bytes.push_back(static_cast<char>(value >> 8U));
    bytes.push_back(static_cast<char>(value & 255U));
}

/**
 * @brief Validate a standard query and render a bounded DNS response.
 * @param input Packet without a transport prefix.
 * @param stream Whether the response is sent over TCP.
 * @param handler Application response factory.
 * @return Response packet, or empty for a non-query or an incomplete header.
 */
std::string AnswerDns(std::string_view input, bool stream, const EventLoop::DnsHandler& handler) {
    if (input.size() < kHeaderSize) {
        return {};
    }
    const auto receivedFlags = ReadDns16(input, 2);
    if ((receivedFlags & 0x8000U) != 0) {
        return {};
    }
    std::string output(kHeaderSize, '\0');
    SetField(output, 0, ReadDns16(input, 0));
    auto flags = static_cast<std::uint16_t>(0x8000U | (receivedFlags & 0x7900U));
    if ((receivedFlags & 0x7800U) != 0) {
        SetField(output, 2, flags | 4U);
        return output;
    }

    DnsQuestion question{};
    auto        end     = kHeaderSize;
    std::size_t edns    = 0;
    unsigned    version = 0;
    if (ReadDns16(input, 4) != 1 || ReadDns16(input, 6) != 0 || ReadDns16(input, 8) != 0 ||
        !ReadName(input, end, &question.name_) || input.size() - end < 4 ||
        !ReadAdditional(input, end + 4, ReadDns16(input, 10), edns, version)) {
        SetField(output, 2, flags | 1U);
        return output;
    }
    question.type_  = ReadDns16(input, end);
    question.class_ = ReadDns16(input, end + 2);
    output.append(input.substr(kHeaderSize, end + 4 - kHeaderSize));
    SetField(output, 4, 1);

    const auto reply = version == 0 ? handler(question) : DnsReply{{}, 0, false};
    flags |= static_cast<std::uint16_t>(
        (reply.code_ <= 15 ? reply.code_ : 2U) | (reply.authoritative_ ? 0x0400U : 0U));
    const auto limit = (stream      ? 65535
                        : edns == 0 ? 512
                                    : std::min(edns, kUdpLimit)) -
                       (edns == 0 ? 0 : kOptSize);
    std::uint16_t answers = 0;
    for (const auto& record : reply.answers_) {
        if (record.data_.size() > limit - output.size() ||
            limit - output.size() - record.data_.size() < 12) {
            // Truncate on a complete resource-record boundary and allow retry over TCP.
            flags |= 0x0200;
            break;
        }
        AppendDns16(output, 0xc00c);
        AppendDns16(output, record.type_);
        AppendDns16(output, question.class_);
        AppendDns16(output, static_cast<std::uint16_t>(record.ttl_ >> 16U));
        AppendDns16(output, static_cast<std::uint16_t>(record.ttl_));
        AppendDns16(output, static_cast<std::uint16_t>(record.data_.size()));
        output.append(record.data_);
        ++answers;
    }
    SetField(output, 2, flags);
    SetField(output, 6, answers);
    if (edns != 0) {
        SetField(output, 10, 1);
        output.push_back('\0');
        AppendDns16(output, 41);
        AppendDns16(output, kUdpLimit);
        AppendDns16(output, version == 0 ? 0 : 0x0100);
        AppendDns16(output, 0);
        AppendDns16(output, 0);
    }
    return output;
}

}  // namespace XOS::Service::Detail
