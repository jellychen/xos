/**
 * @file websocket-request.cc
 * @brief Parses one HTTP discovery request or WebSocket upgrade for the local
 * debugger.
 */

#include "websocket-request.h"

#include "common/numerics/sha1-block.h"
#include "common/strings/ascii.h"
#include "common/strings/base64.h"

#include <algorithm>
#include <array>
#include <span>

namespace XOS::Interpreter::Detail {

namespace {

using Common::EqualsIgnoreAsciiCase;
using Common::TrimAsciiWhitespace;

/**
 * @brief HTTP request line, field separators and the only accepted method.
 */
constexpr std::string_view kHttpSuffix = " HTTP/1.1";
constexpr std::string_view kLineEnd    = "\r\n";
constexpr std::string_view kWhitespace = " \t";
constexpr std::string_view kGetMethod  = "GET";

/**
 * @brief Loopback authorities and browser origins allowed to attach to DevTools.
 */
constexpr std::string_view                kLoopback  = "127.0.0.1";
constexpr std::string_view                kLocalhost = "localhost";
constexpr std::array<std::string_view, 4> kDevToolsOrigins{
    "devtools://devtools",
    "chrome-devtools://devtools",
    "chrome://inspect",
    "https://chrome-devtools-frontend.appspot.com"};

/**
 * @brief Case-insensitive HTTP field names. Upgrade is also a Connection token.
 */
constexpr std::string_view kHost             = "Host";
constexpr std::string_view kOrigin           = "Origin";
constexpr std::string_view kUpgrade          = "Upgrade";
constexpr std::string_view kConnection       = "Connection";
constexpr std::string_view kVersionHeader    = "Sec-WebSocket-Version";
constexpr std::string_view kKeyHeader        = "Sec-WebSocket-Key";
constexpr std::string_view kTransferEncoding = "Transfer-Encoding";
constexpr std::string_view kContentLength    = "Content-Length";
constexpr std::string_view kEmptyLength      = "0";

/**
 * @brief Protocol version, upgrade name, Base64 nonce padding and RFC 6455 GUID.
 */
constexpr std::string_view kVersion      = "13";
constexpr std::string_view kProtocol     = "websocket";
constexpr std::string_view kNoncePadding = "==";
constexpr std::string_view kGuid         = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

/**
 * @brief Check each token of a comma-separated Connection field.
 * @param list HTTP connection options borrowed from the upgrade request.
 * @return True when Upgrade is present as a complete token.
 */
[[nodiscard]] bool HasUpgrade(std::string_view list) noexcept {
    while (!list.empty()) {
        /*
         * Split before trimming optional whitespace around each token.
         */
        const auto comma = list.find(',');
        if (EqualsIgnoreAsciiCase(TrimAsciiWhitespace(list.substr(0, comma)), kUpgrade)) {
            return true;
        }
        if (comma == std::string_view::npos) {
            break;
        }
        list.remove_prefix(comma + 1);
    }
    return false;
}

}  // namespace

/**
 * @brief Read a single HTTP/1.1 request without a body.
 * @param headers Borrowed request through the terminating blank line. Keep alive
 * while reading fields.
 * @return True on success. Discard this object on failure.
 */
bool WebSocketRequest::Parse(std::string_view headers) noexcept {
    /*
     * The request line ends before any field and must have a nonempty method and
     * target.
     */
    const auto lineEnd = headers.find(kLineEnd);
    const auto first   = headers.substr(0, lineEnd);
    const auto space   = first.find(' ');
    if (lineEnd == std::string_view::npos || !space || space == std::string_view::npos ||
        !first.ends_with(kHttpSuffix) || space + 1 >= first.size() - kHttpSuffix.size()) {
        return false;
    }
    method_ = first.substr(0, space);
    path_   = first.substr(space + 1, first.size() - kHttpSuffix.size() - space - 1);
    if (path_.find_first_of(kWhitespace) != std::string_view::npos) {
        return false;
    }
    path_ = path_.substr(0, path_.find('?'));
    headers.remove_prefix(lineEnd + kLineEnd.size());

    /*
     * The caller stops at the first blank line. Any bytes beyond it belong to the frame decoder.
     */
    while (!headers.empty()) {
        /*
         * Keep views into the original request until the upgrade decision is
         * complete.
         */
        const auto end = headers.find(kLineEnd);
        if (end == std::string_view::npos) {
            return false;
        }
        const auto line = headers.substr(0, end);
        headers.remove_prefix(end + kLineEnd.size());
        if (line.empty()) {
            return headers.empty();
        }
        if (!ReadField(line)) {
            return false;
        }
    }
    return false;
}

/**
 * @brief Check the loopback authority and the optional browser origin.
 * @param port Bound TCP port in host byte order.
 * @return True for direct clients or recognized DevTools origins on this listener.
 * @throws std::bad_alloc If formatting the port fails.
 */
bool WebSocketRequest::IsLocal(std::uint16_t port) const {
    /*
     * A supplied port must match the listener, including for the localhost alias.
     */
    const auto colon = host_.find(':');
    const auto name  = host_.substr(0, colon);
    if ((name != kLoopback && !EqualsIgnoreAsciiCase(name, kLocalhost)) ||
        (colon != std::string_view::npos && host_.substr(colon + 1) != std::to_string(port))) {
        return false;
    }
    return origin_.empty() ||
           std::ranges::find(kDevToolsOrigins, origin_) != kDevToolsOrigins.end();
}

/**
 * @brief Check the method accepted by the discovery and upgrade routes.
 * @return True for an exact GET method.
 */
bool WebSocketRequest::IsGet() const noexcept {
    return method_ == kGetMethod;
}

/**
 * @brief Read the target path without the query string.
 * @return View valid until the request header buffer changes.
 */
std::string_view WebSocketRequest::GetPath() const noexcept {
    return path_;
}

/**
 * @brief Validate the version and nonce and derive the RFC 6455 response.
 * @return Owned Sec-WebSocket-Accept value, or an empty string for an invalid
 * upgrade.
 * @throws std::bad_alloc If allocating a Base64 buffer fails.
 */
std::string WebSocketRequest::GetAcceptKey() const {
    /*
     * A canonical 16-byte nonce has exactly 24 Base64 characters with two padding bytes.
     */
    if (version_ != kVersion || !HasUpgrade(connection_) ||
        !EqualsIgnoreAsciiCase(upgrade_, kProtocol) || key_.size() != 24 ||
        !key_.ends_with(kNoncePadding) || !Common::DecodeBase64(key_, 16)) {
        return {};
    }

    /*
     * The encoded key and fixed GUID occupy 60 bytes, so padding requires two
     * SHA-1 blocks.
     */
    std::array<std::uint8_t, 128> padded{};
    std::copy(key_.begin(), key_.end(), padded.begin());
    std::copy(kGuid.begin(), kGuid.end(), padded.begin() + key_.size());

    /*
     * Only the last two octets of the big-endian bit length can be nonzero.
     */
    const auto length = key_.size() + kGuid.size();
    padded[length]    = 0x80;
    padded[126]       = static_cast<std::uint8_t>((length * 8) >> 8);
    padded[127]       = static_cast<std::uint8_t>(length * 8);

    /*
     * The five standard initial words are updated in block order by Common.
     */
    std::array<std::uint32_t, 5> state{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    Common::Detail::Sha1Block(state, std::span(padded).first<64>());
    Common::Detail::Sha1Block(state, std::span(padded).last<64>());

    /*
     * Serialize each updated word in network order for the response header.
     */
    std::array<std::uint8_t, 20> digest{};
    for (std::size_t i = 0; i < digest.size(); ++i) {
        digest[i] = static_cast<std::uint8_t>(state[i / 4] >> (24 - 8 * (i % 4)));
    }
    return Common::EncodeBase64(digest);
}

/**
 * @brief Retain only routing and upgrade fields, rejecting ambiguous duplicates.
 * @param line Header line without its CRLF terminator.
 * @return True if this field can be accepted or ignored.
 */
bool WebSocketRequest::ReadField(std::string_view line) noexcept {
    /*
     * A field name must be nonempty and touch the colon without intervening
     * whitespace.
     */
    const auto colon = line.find(':');
    if (!colon || colon == std::string_view::npos || line.find_first_of(kWhitespace) < colon) {
        return false;
    }

    /*
     * A null destination denotes a field that does not participate in routing or
     * upgrade.
     */
    const auto        name  = line.substr(0, colon);
    const auto        value = TrimAsciiWhitespace(line.substr(colon + 1));
    std::string_view* field = nullptr;
    if (EqualsIgnoreAsciiCase(name, kHost)) {
        field = &host_;
    } else if (EqualsIgnoreAsciiCase(name, kOrigin)) {
        field = &origin_;
    } else if (EqualsIgnoreAsciiCase(name, kUpgrade)) {
        field = &upgrade_;
    } else if (EqualsIgnoreAsciiCase(name, kConnection)) {
        field = &connection_;
    } else if (EqualsIgnoreAsciiCase(name, kVersionHeader)) {
        field = &version_;
    } else if (EqualsIgnoreAsciiCase(name, kKeyHeader)) {
        field = &key_;
    } else if (
        EqualsIgnoreAsciiCase(name, kTransferEncoding) ||
        (EqualsIgnoreAsciiCase(name, kContentLength) && value != kEmptyLength)) {
        return false;
    }
    if (field) {
        if (!field->empty() || value.empty()) {
            return false;
        }
        *field = value;
    }
    return true;
}

}  // namespace XOS::Interpreter::Detail
