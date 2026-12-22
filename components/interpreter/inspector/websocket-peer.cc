/**
 * @file websocket-peer.cc
 * @brief Buffers HTTP and WebSocket traffic for one network-thread connection.
 */

#include "websocket-peer.h"

#include "common/strings/utf8.h"

#include <array>
#include <utility>

namespace XOS::Interpreter::Detail {

namespace {

/**
 * @brief Fixed parts of an HTTP discovery response around status and content length.
 */
constexpr std::string_view kHttpVersion = "HTTP/1.1 ";
constexpr std::string_view kResponseHeaders =
    "\r\nContent-Type: application/json; charset=utf-8\r\n"
    "Cache-Control: no-store\r\n"
    "Content-Security-Policy: frame-ancestors 'none'\r\n"
    "Connection: close\r\n"
    "Content-Length: ";
constexpr std::string_view kHeaderEnd = "\r\n\r\n";

}  // namespace

/**
 * @brief Append one bounded read and retire bytes already processed.
 * @return False if the connection closed or the read failed.
 * @throws std::bad_alloc If the input buffer cannot grow.
 */
bool WebSocketPeer::Read() {
    /*
     * Compact once per receive so a packet with many small frames is processed in
     * linear time.
     */
    std::array<char, 16384> buffer;
    const int               count = socket_.Read(buffer);
    if (count < 0) {
        return false;
    }
    if (!count) {
        return true;
    }
    input_.erase(0, consumed_);
    consumed_ = 0;
    input_.append(buffer.data(), static_cast<std::size_t>(count));
    if (output_.empty()) {
        progress_ = std::chrono::steady_clock::now();
    }
    return true;
}

/**
 * @brief Advance one nonblocking write while preserving any unsent suffix.
 * @return False on write failure or after the final close response has drained.
 */
bool WebSocketPeer::Write() noexcept {
    /*
     * The offset always refers to this buffer, even when a pong is appended
     * during a write.
     */
    const auto count = socket_.Write(std::string_view(output_).substr(written_));
    if (count < 0) {
        return false;
    }
    if (!count) {
        return true;
    }
    progress_ = std::chrono::steady_clock::now();
    written_ += static_cast<std::size_t>(count);
    if (written_ == output_.size()) {
        written_ = 0;
        output_.clear();
        return !closing_;
    }
    return true;
}

/**
 * @brief Prepare a single response for a non-upgraded HTTP request.
 * @param status HTTP status code and reason phrase.
 * @param body JSON copied into the wire buffer, empty for errors.
 * @throws std::bad_alloc If composing the reply fails.
 */
void WebSocketPeer::Reply(std::string_view status, std::string_view body) {
    output_ = kHttpVersion;
    output_.append(status);
    output_ += kResponseHeaders;
    output_ += std::to_string(body.size());
    output_ += kHeaderEnd;
    output_.append(body);
    closing_ = true;
}

/**
 * @brief Start writing an unfragmented DevTools response.
 * @param text Complete UTF-8 message borrowed until return.
 * @throws std::bad_alloc If the frame buffer cannot grow.
 */
void WebSocketPeer::SendText(std::string_view text) {
    AppendFrame(1, text);
    progress_ = std::chrono::steady_clock::now();
}

/**
 * @brief Decode available frames and process interleaved control frames.
 * @return One owned UTF-8 message, or no value on incomplete input or a closing
 * peer.
 * @throws std::bad_alloc If buffering fragments or a control response fails.
 */
std::optional<std::string> WebSocketPeer::NextMessage() {
    /*
     * Only consume a frame after its declared payload is available. A split UTF-8 scalar
     * is legal across continuation frames and is validated once the entire message arrives.
     */
    while (!closing_ && input_.size() - consumed_ >= 2) {
        /*
         * Read unsigned octets from the current frame without imposing alignment
         * requirements.
         */
        auto*          data      = reinterpret_cast<unsigned char*>(input_.data() + consumed_);
        const auto     available = input_.size() - consumed_;
        const bool     final     = (data[0] & 0x80) != 0;
        const unsigned opcode    = data[0] & 0x0f;
        const bool     control   = opcode >= 8;
        const unsigned marker    = data[1] & 0x7f;

        /*
         * No extensions are negotiated. Client frames require masking and control frames
         * must be final. A continuation is valid only while a text message is open.
         */
        if ((data[0] & 0x70) || !(data[1] & 0x80) || (control && (!final || marker > 125)) ||
            (opcode > 2 && opcode < 8) || opcode > 10 ||
            (!control && ((opcode == 0) != fragmented_))) {
            Close(1002);
            break;
        }
        if (opcode == 2) {
            Close(1003);
            break;
        }

        /*
         * The header contains two fixed bytes, an optional length and the four-byte
         * mask.
         */
        const std::size_t extra  = marker == 127 ? 8 : marker == 126 ? 2 : 0;
        const std::size_t header = 2 + extra + 4;
        if (available < header) {
            break;
        }

        /*
         * Decode in network order and check canonical length before narrowing to
         * size_t.
         */
        std::uint64_t size = extra ? 0 : marker;
        for (std::size_t i = 0; i < extra; ++i) {
            size = (size << 8) | data[2 + i];
        }
        if ((extra == 2 && size < 126) || (extra == 8 && (size <= 65535 || size >> 63))) {
            Close(1002);
            break;
        }
        if (!control && size > kWebSocketBytes - message_.size()) {
            Close(1009);
            break;
        }
        if (size > available - header) {
            break;
        }

        /*
         * Unmask exactly once after the entire frame has arrived.
         */
        const auto length = static_cast<std::size_t>(size);
        for (std::size_t i = 0; i < length; ++i) {
            data[header + i] ^= data[header - 4 + (i % 4)];
        }

        /*
         * The payload remains valid through control handling or copying into the text
         * buffer.
         */
        const std::string_view payload(input_.data() + consumed_ + header, length);
        consumed_ += header + length;
        if (control) {
            HandleControl(opcode, payload);
            continue;
        }
        message_.append(payload);
        fragmented_ = !final;
        if (final) {
            if (!Common::IsValidUtf8(message_)) {
                Close(1007);
                break;
            }
            return std::exchange(message_, std::string{});
        }
    }
    return std::nullopt;
}

/**
 * @brief Report a protocol failure and stop accepting commands.
 * @param code Two-byte WebSocket status code.
 * @throws std::bad_alloc If the close frame cannot be buffered.
 */
void WebSocketPeer::Close(unsigned code) {
    /*
     * Serialize the close status in network order without a reason string.
     */
    const char bytes[] = {static_cast<char>(code >> 8), static_cast<char>(code)};
    AppendFrame(8, std::string_view(bytes, 2));
    closing_ = true;
}

/**
 * @brief Append one final, unmasked server frame using the shortest length field.
 * @param opcode Text, close or pong opcode.
 * @param payload Bytes copied into the write buffer.
 * @throws std::bad_alloc If the write buffer cannot grow.
 */
void WebSocketPeer::AppendFrame(unsigned opcode, std::string_view payload) {
    /*
     * A 64-bit temporary keeps all shifts valid even when size_t is narrower.
     */
    const std::uint64_t size = payload.size();
    output_.push_back(static_cast<char>(0x80 | opcode));
    if (size < 126) {
        output_.push_back(static_cast<char>(size));
    } else {
        /*
         * Extended lengths use two or eight bytes in big-endian order.
         */
        const int bytes = size <= 65535 ? 2 : 8;
        output_.push_back(static_cast<char>(bytes == 2 ? 126 : 127));
        for (int i = bytes - 1; i >= 0; --i) {
            output_.push_back(static_cast<char>(size >> (8 * i)));
        }
    }
    output_.append(payload);
}

/**
 * @brief Process a close, ping or unsolicited pong independently of fragment state.
 * @param opcode Validated control frame opcode.
 * @param payload Unmasked control payload at most 125 bytes long.
 * @throws std::bad_alloc If an acknowledgement cannot be buffered.
 */
void WebSocketPeer::HandleControl(unsigned opcode, std::string_view payload) {
    if (opcode == 9) {
        /*
         * Allow a small control backlog even when a full-size reply is still being written.
         */
        if (output_.size() > kWebSocketBytes + 1024) {
            Close(1009);
        } else {
            AppendFrame(10, payload);
        }
        return;
    }
    if (opcode != 8) {
        return;
    }

    /*
     * A close payload is empty or starts with a two-byte status and a UTF-8 reason.
     */
    if (payload.size() == 1) {
        return Close(1002);
    }
    if (payload.size() >= 2) {
        /*
         * Interpret bytes as unsigned even when the default char type is signed.
         */
        const unsigned code =
            256u * static_cast<unsigned char>(payload[0]) + static_cast<unsigned char>(payload[1]);
        if (code < 1000 || code == 1004 || code == 1005 || code == 1006 ||
            (code > 1014 && code < 3000) || code >= 5000) {
            return Close(1002);
        }
        if (!Common::IsValidUtf8(payload.substr(2))) {
            return Close(1007);
        }
    }
    AppendFrame(8, payload);
    closing_ = true;
}

}  // namespace XOS::Interpreter::Detail
