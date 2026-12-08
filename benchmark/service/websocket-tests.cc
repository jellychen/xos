/**
 * @file websocket-tests.cc
 * @brief Exercises WebSocket upgrade, payload framing, and close validation.
 */

#include "protocol-tests.h"

#include "../../components/service/protocol/websocket/websocket.h"

namespace XOS::Service::Tests {
namespace {

using namespace std::string_view_literals;

/**
 * @brief Construct a client frame with a zero-valued masking key.
 */
std::string ClientFrame(unsigned opcode, std::string_view payload, bool final = true) {
    auto frame = Detail::WriteWebSocketFrame(opcode, payload);
    if (!final) {
        frame[0] &= 0x7f;
    }
    const auto size = static_cast<unsigned char>(frame[1]);
    frame[1]        = static_cast<char>(size | 0x80);
    frame.insert(size <= 125 ? 2 : (size == 126 ? 4 : 10), 4, '\0');
    return frame;
}

/**
 * @brief Check a standalone frame with no preceding fragments.
 */
void CheckFrame(std::string_view input, int expected, std::string_view example) {
    Detail::WebSocketState state;
    std::size_t            offset = 0;
    std::string            payload;
    Check(Detail::ReadWebSocketFrame(state, input, offset, payload) == expected, example);
    if (expected == -1) {
        Check(offset == 0, "incomplete frame remains buffered");
    }
}

}  // namespace

void TestWebSocket() {
    using Detail::IsUpgrade;
    using Detail::UpgradeWebSocket;
    HttpRequest request;
    request.method_  = "GET";
    request.version_ = "HTTP/1.1";
    Check(!IsUpgrade(request), "ordinary HTTP request");
    request.headers_ = {
        {"connection", "keep-alive, Upgrade"}
    };
    Check(IsUpgrade(request), "connection advertises upgrade");
    std::string response;
    Check(UpgradeWebSocket(request, response) == 400, "missing Upgrade header");
    request.headers_.emplace_back("upgrade", "websocket");
    Check(UpgradeWebSocket(request, response) == 426, "missing version");
    request.headers_.emplace_back("sec-websocket-version", "12");
    Check(UpgradeWebSocket(request, response) == 426, "unsupported version");
    request.headers_.back().second = "13";
    Check(UpgradeWebSocket(request, response) == 400, "missing key");
    request.headers_.emplace_back("sec-websocket-key", "short");
    Check(UpgradeWebSocket(request, response) == 400, "key length");
    request.headers_.back().second = std::string(22, '!') + "==";
    Check(UpgradeWebSocket(request, response) == 400, "invalid key encoding");
    request.headers_.back().second = std::string(24, 'a');
    Check(UpgradeWebSocket(request, response) == 400, "missing key padding");
    request.headers_.back().second = "dGhlIHNhbXBsZSBub25jZQ==";
    Check(UpgradeWebSocket(request, response) == 101, "WebSocket upgrade");
    Check(response.find("s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") != response.npos, "handshake accept");
    request.headers_.emplace_back("sec-websocket-key", "dGhlIHNhbXBsZSBub25jZQ==");
    Check(UpgradeWebSocket(request, response) == 400, "duplicate key");
    request.headers_.pop_back();
    request.headers_.emplace_back("sec-websocket-version", "13");
    Check(UpgradeWebSocket(request, response) == 426, "duplicate version");
    request.headers_.pop_back();
    request.method_ = "POST";
    Check(UpgradeWebSocket(request, response) == 400, "invalid upgrade method");
    request.method_  = "GET";
    request.version_ = "HTTP/1.0";
    Check(UpgradeWebSocket(request, response) == 400, "invalid upgrade HTTP version");
    request.version_ = "HTTP/1.1";
    request.body_    = "body";
    Check(UpgradeWebSocket(request, response) == 400, "upgrade with body");
    request.body_.clear();
    request.headers_.emplace_back("transfer-encoding", "chunked");
    Check(UpgradeWebSocket(request, response) == 400, "upgrade with transfer coding");
    request.headers_.pop_back();
    request.headers_.erase(request.headers_.begin());
    Check(UpgradeWebSocket(request, response) == 400, "missing Connection token");

    CheckFrame("\x82"sv, -1, "partial base header");
    CheckFrame("\x82\xfe\x01"sv, -1, "partial extended header");
    CheckFrame("\x82\x81\0\0\0\0"sv, -1, "partial payload");
    CheckFrame("\x82\x00"sv, 1002, "missing client mask");
    CheckFrame("\xc2\x80"sv, 1002, "reserved bits");
    CheckFrame(ClientFrame(3, ""), 1002, "reserved data opcode");
    CheckFrame(ClientFrame(11, ""), 1002, "reserved control opcode");
    CheckFrame(ClientFrame(9, "", false), 1002, "fragmented control frame");
    CheckFrame(ClientFrame(9, std::string(126, 'x')), 1002, "oversized control payload");
    CheckFrame(ClientFrame(0, ""), 1002, "unexpected continuation");
    CheckFrame("\x82\xfe\0\x7d"sv, 1002, "noncanonical 16-bit length");
    CheckFrame("\x82\xff\0\0\0\0\0\0\xff\xff"sv, 1002, "noncanonical 64-bit length");
    CheckFrame("\x82\xff\x80\0\0\0\0\0\0\0"sv, 1002, "reserved length bit");
    CheckFrame("\x82\xff\0\0\0\0\0\x10\0\x01"sv, 1009, "message exceeds configured limit");
    CheckFrame(ClientFrame(1, "\xff"sv), 1007, "invalid text encoding");
    CheckFrame(ClientFrame(8, "\0"sv), 1002, "incomplete close status");
    for (const auto status :
         {"\x03\xe7"sv, "\x03\xec"sv, "\x03\xed"sv, "\x03\xee"sv, "\x07\xd0"sv, "\x13\x88"sv}) {
        CheckFrame(ClientFrame(8, status), 1002, "invalid close code");
    }
    CheckFrame(ClientFrame(8, "\x03\xe8\xff"sv), 1007, "invalid close reason");
    CheckFrame(ClientFrame(8, "\x03\xe8"sv), 8, "normal close");
    CheckFrame(ClientFrame(8, "\x0b\xb8"sv), 8, "application close");
    CheckFrame(ClientFrame(8, ""), 8, "empty close");
    CheckFrame(ClientFrame(10, "pong"), 10, "pong");

    for (const auto size : {125U, 126U, 65535U, 65536U}) {
        const std::string      bytes(size, 'q');
        const auto             frame = ClientFrame(2, bytes);
        Detail::WebSocketState state;
        std::size_t            offset = 0;
        std::string            payload;
        Check(
            Detail::ReadWebSocketFrame(state, frame, offset, payload) == 2 &&
                offset == frame.size() && payload == bytes,
            "binary length boundary");
    }

    const auto             first  = ClientFrame(1, "\xc3"sv, false);
    const auto             final  = ClientFrame(0, "\xa9"sv);
    const auto             frames = first + final;
    Detail::WebSocketState state;
    std::size_t            offset = 0;
    std::string            payload;
    Check(
        Detail::ReadWebSocketFrame(state, frames, offset, payload) == 0 && offset == first.size(),
        "retain fragmented UTF-8");
    std::size_t standaloneOffset = 0;
    Check(
        Detail::ReadWebSocketFrame(state, ClientFrame(2, ""), standaloneOffset, payload) == 1002,
        "new data frame during fragmentation");
    Check(
        Detail::ReadWebSocketFrame(state, frames, offset, payload) == 1 &&
            payload == "\xc3\xa9"sv && offset == frames.size(),
        "reassemble UTF-8");
}

}  // namespace XOS::Service::Tests
