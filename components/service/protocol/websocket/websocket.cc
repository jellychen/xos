/**
 * @file websocket.cc
 * @brief Handles the version 13 opening handshake, masking, fragmentation and control frames.
 */

#include "websocket.h"
#include "../http/http-parser.h"

#include "../../../../common/numerics/sha1-block.h"
#include "../../../../common/strings/base64.h"
#include "../../../../common/strings/utf8.h"

#include <algorithm>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Compute the RFC 6455 accept value for a canonical 24-byte challenge.
 * @param key Validated padded Base64 challenge.
 * @return Base64 representation of the required SHA-1 digest.
 */
std::string AcceptKey(std::string_view key) {
    constexpr std::string_view   kGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    std::array<std::uint8_t, 64> block{};
    std::copy(key.begin(), key.end(), block.begin());
    std::copy(kGuid.begin(), kGuid.end(), block.begin() + key.size());
    block[60] = 0x80;
    std::array<std::uint32_t, 5> state{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    Common::Detail::Sha1Block(state, block);
    block.fill(0);
    block[62] = 1;
    block[63] = 224;
    Common::Detail::Sha1Block(state, block);

    std::array<std::uint8_t, 20> digest{};
    for (std::size_t index = 0; index < digest.size(); ++index) {
        digest[index] = static_cast<std::uint8_t>(state[index / 4] >> (24 - index % 4 * 8));
    }
    return Common::EncodeBase64(digest);
}

/**
 * @brief Check whether the peer may place a status code in a close frame.
 * @param code Received unsigned status.
 * @return True for defined protocol codes and application ranges.
 */
bool IsCloseCode(unsigned code) {
    return (code >= 1000 && code <= 1014 && code != 1004 && code != 1005 && code != 1006) ||
           (code >= 3000 && code <= 4999);
}

}  // namespace

/**
 * @brief Detect an upgrade attempt before dispatching to the regular HTTP handler.
 * @param request Borrowed HTTP request.
 * @return True when relevant upgrade headers appear.
 */
bool IsUpgrade(const HttpRequest& request) {
    return !request.GetHeader("upgrade").empty() || HasToken(request, "connection", "upgrade");
}

/**
 * @brief Validate the handshake and compute its challenge response.
 * @param request Borrowed HTTP request.
 * @param response Output 101 response.
 * @return 101 on success, 426 for a version mismatch, or 400 for invalid input.
 */
unsigned UpgradeWebSocket(const HttpRequest& request, std::string& response) {
    if (request.method_ != "GET" || request.version_ != "HTTP/1.1" || !request.body_.empty() ||
        !request.GetHeader("transfer-encoding").empty() ||
        !HasToken(request, "upgrade", "websocket") || !HasToken(request, "connection", "upgrade")) {
        return 400;
    }
    const auto version  = request.GetHeader("sec-websocket-version");
    const auto key      = request.GetHeader("sec-websocket-key");
    unsigned   versions = 0;
    unsigned   keys     = 0;
    for (const auto& [name, value] : request.headers_) {
        versions += name == "sec-websocket-version";
        keys += name == "sec-websocket-key";
    }
    if (versions != 1 || version != "13") {
        return 426;
    }
    if (keys != 1 || key.size() != 24 || !key.ends_with("==")) {
        return 400;
    }
    // Twenty-four symbols with two padding bytes encode the required sixteen-byte nonce.
    if (!Common::DecodeBase64(key, 16)) {
        return 400;
    }
    response =
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ";
    response.append(AcceptKey(key)).append("\r\n\r\n");
    return 101;
}

/**
 * @brief Extract a complete frame and validate message boundaries and UTF-8.
 * @param state Persistent fragmented-message state.
 * @param input Borrowed wire bytes.
 * @param offset In/out cursor into input.
 * @param payload Receives decoded bytes for a complete message or control frame.
 * @return Completion opcode, zero for no message, -1 for partial input, or a close status.
 */
int ReadWebSocketFrame(
    WebSocketState&  state,
    std::string_view input,
    std::size_t&     offset,
    std::string&     payload) {
    input.remove_prefix(offset);
    if (input.size() < 2) {
        return -1;
    }
    const auto     first   = static_cast<unsigned char>(input[0]);
    const auto     second  = static_cast<unsigned char>(input[1]);
    const unsigned opcode  = first & 15U;
    const bool     final   = (first & 0x80U) != 0;
    const bool     control = opcode >= 8;
    std::uint64_t  length  = second & 127U;
    std::size_t    header  = 2;
    if ((first & 0x70U) != 0 || (second & 0x80U) == 0 || (opcode >= 3 && opcode <= 7) ||
        opcode > 10 || (control && (!final || length > 125)) ||
        (!control && ((opcode == 0) != (state.opcode_ != 0)))) {
        return 1002;
    }
    if (length >= 126) {
        const auto bytes = length == 126 ? 2U : 8U;
        header += bytes;
        if (input.size() < header) {
            return -1;
        }
        length = 0;
        for (std::size_t index = 2; index < header; ++index) {
            length = (length << 8) | static_cast<unsigned char>(input[index]);
        }
        if ((bytes == 2 && length < 126) || (bytes == 8 && (length < 65536 || length >> 63))) {
            return 1002;
        }
    }
    if (!control && length > kWebSocketMessageLimit - state.message_.size()) {
        return 1009;
    }
    if (input.size() < header + 4 + length) {
        return -1;
    }
    payload.resize(static_cast<std::size_t>(length));
    for (std::size_t index = 0; index < payload.size(); ++index) {
        payload[index] = static_cast<char>(
            static_cast<unsigned char>(input[header + 4 + index]) ^
            static_cast<unsigned char>(input[header + index % 4]));
    }
    offset += header + 4 + payload.size();

    if (opcode == 8) {
        if (payload.size() == 1) {
            return 1002;
        }
        if (payload.size() >= 2) {
            const unsigned code = (static_cast<unsigned char>(payload[0]) << 8U) |
                                  static_cast<unsigned char>(payload[1]);
            if (!IsCloseCode(code)) {
                return 1002;
            }
            if (!Common::IsValidUtf8(std::string_view(payload).substr(2))) {
                return 1007;
            }
        }
    }
    if (control) {
        return static_cast<int>(opcode);
    }
    const auto messageOpcode = opcode == 0 ? state.opcode_ : opcode;
    if (!final) {
        state.opcode_ = messageOpcode;
        state.message_.append(payload);
        return 0;
    }
    if (state.opcode_ != 0) {
        state.message_.append(payload);
        payload       = std::exchange(state.message_, {});
        state.opcode_ = 0;
    }
    if (messageOpcode == 1 && !Common::IsValidUtf8(payload)) {
        return 1007;
    }
    return static_cast<int>(messageOpcode);
}

/**
 * @brief Prefix payload bytes with an unmasked, final WebSocket frame header.
 * @param opcode Low four-bit RFC 6455 operation code.
 * @param payload Borrowed bytes, bounded by the caller.
 * @return Owned message ready for transmission.
 */
std::string WriteWebSocketFrame(unsigned opcode, std::string_view payload) {
    const std::uint64_t length = payload.size();
    std::string         frame;
    frame.reserve(payload.size() + 10);
    frame.push_back(static_cast<char>(0x80U | opcode));
    if (length < 126) {
        frame.push_back(static_cast<char>(length));
    } else {
        const int bytes = length <= 65535 ? 2 : 8;
        frame.push_back(static_cast<char>(bytes == 2 ? 126 : 127));
        for (int index = bytes - 1; index >= 0; --index) {
            frame.push_back(static_cast<char>((length >> (8 * index)) & 255U));
        }
    }
    frame.append(payload);
    return frame;
}

}  // namespace XOS::Service::Detail
