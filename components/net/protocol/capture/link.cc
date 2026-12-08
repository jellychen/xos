/**
 * @file link.cc
 * @brief Routes supported capture link layers through the shared packet decoders.
 */

#include "link.h"
#include "link-payload.h"
#include "packet-decoder.h"

#include "common/memory/endian.h"
#include <utility>

namespace Net::Detail {

using Bytes = std::span<const std::uint8_t>;

/**
 * @brief Check whether the decoder understands a capture link type.
 * @param linkType Active link type.
 * @return True when packet decoding is available.
 */
bool SupportsCaptureLink(CaptureLink linkType) noexcept {
    switch (linkType) {
    case CaptureLink::ETHERNET:
    case CaptureLink::LINUX_COOKED:
    case CaptureLink::LINUX_COOKED_V2:
    case CaptureLink::NULL_LOOPBACK:
    case CaptureLink::LOOPBACK:
    case CaptureLink::RAW_IP:
    case CaptureLink::IPV4:
    case CaptureLink::IPV6:            return true;
    default:                           return false;
    }
}

/**
 * @brief Remove the link header and dispatch to the relevant protocol decoder.
 * @param linkType capture link type.
 * @param bytes Captured frame bytes.
 * @return Decoded protocol data if this is a supported packet.
 */
static std::optional<CapturedPacket::Payload> DecodePayload(CaptureLink linkType, Bytes bytes) {
    std::size_t offset;
    std::size_t typeOffset;
    switch (linkType) {
    case CaptureLink::ETHERNET: return PacketDecoder::DecodeEthernet(bytes);
    case CaptureLink::LINUX_COOKED:
        offset     = 16;
        typeOffset = 14;
        break;
    case CaptureLink::LINUX_COOKED_V2:
        offset     = 20;
        typeOffset = 0;
        break;
    case CaptureLink::NULL_LOOPBACK:
    case CaptureLink::LOOPBACK:
    case CaptureLink::RAW_IP:
    case CaptureLink::IPV4:
    case CaptureLink::IPV6:          {
        const auto headerSize =
            linkType == CaptureLink::NULL_LOOPBACK || linkType == CaptureLink::LOOPBACK ? 4u : 0u;
        if (bytes.size() <= headerSize) {
            return std::nullopt;
        }
        const auto version = static_cast<std::uint8_t>(bytes[headerSize] >> 4);
        if ((version != 4 && version != 6) || (linkType == CaptureLink::IPV4 && version != 4) ||
            (linkType == CaptureLink::IPV6 && version != 6)) {
            return std::nullopt;
        }
        if (headerSize != 0) {
            auto family = XOS::Common::ReadBigEndian<std::uint32_t>(bytes).value();
            if (linkType == CaptureLink::NULL_LOOPBACK && family > 255) {
                family = XOS::Common::ReadLittleEndian<std::uint32_t>(bytes).value();
            }
            if ((version == 4 && family != 2) ||
                (version == 6 && family != 10 && family != 24 && family != 28 && family != 30)) {
                return std::nullopt;
            }
        }
        return PacketDecoder::DecodeIp(bytes.subspan(headerSize));
    }
    default: return std::nullopt;
    }

    return DecodeLinkPayload(bytes, offset, typeOffset);
}

/**
 * @brief Decode a supported packet and preserve the capture metadata.
 * @param linkType Link layer carried by the capture record.
 * @param bytes Captured bytes, which need not include the entire frame.
 * @param wireSize Original length before truncation, in bytes.
 * @param timestamp Unix epoch timestamp in microseconds.
 * @return Owned observation, or an empty value for an unrelated or malformed packet.
 */
std::optional<CapturedPacket> DecodeCapturePacket(
    CaptureLink               linkType,
    Bytes                     bytes,
    std::uint32_t             wireSize,
    std::chrono::microseconds timestamp) {
    if (auto payload = DecodePayload(linkType, bytes)) {
        return CapturedPacket{
            timestamp, static_cast<std::uint32_t>(bytes.size()), wireSize, std::move(*payload)};
    }
    return std::nullopt;
}

}  // namespace Net::Detail
