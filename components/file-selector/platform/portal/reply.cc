/**
 * @file reply.cc
 * @brief Decodes session-bus frames and local file URIs without fixed path buffers.
 */

#include "reply.h"

#include <charconv>
#include <utility>

namespace XOS::FileSelector::Detail::Portal {

/**
 * @brief Enforce container bounds before advancing past padding or data.
 * @param count Number of bytes requested.
 * @param alignment Power-of-two byte boundary.
 * @return Borrowed bytes or an empty view on failure.
 */
std::string_view Reader::Take(std::size_t count, std::size_t alignment) noexcept {
    /*
     * The frame limit keeps alignment arithmetic in range even on 32-bit systems.
     */
    const auto start = (offset_ + alignment - 1) & ~(alignment - 1);
    if (offset_ > bytes_.size() || start > bytes_.size() || count > bytes_.size() - start) {
        offset_ = std::string_view::npos;
        return {};
    }
    offset_ = start + count;
    return bytes_.substr(start, count);
}

/**
 * @brief Assemble an aligned word in the sender's byte order.
 * @return Value or zero after an incomplete read.
 */
unsigned Reader::Word() noexcept {
    /*
     * Byte loads avoid alignment assumptions on the receive buffer.
     */
    const auto bytes = Take(4, 4);
    unsigned   value = 0;
    for (unsigned i = 0; i < bytes.size(); ++i) {
        value |= static_cast<unsigned>(static_cast<unsigned char>(bytes[i]))
                 << (8 * (big_endian_ ? 3 - i : i));
    }
    return value;
}

/**
 * @brief Reject missing terminators and embedded NUL bytes.
 * @param signature True for a D-Bus signature instead of a string or object path.
 * @return Borrowed payload, empty on failure.
 */
std::string_view Reader::Text(bool signature) noexcept {
    /*
     * Signatures carry a byte count while ordinary strings use a full word.
     */
    const auto length = signature ? Take(1) : std::string_view{};
    const auto count =
        signature ? (length.empty() ? 0u : static_cast<unsigned char>(length[0])) : Word();
    const auto value = Take(count);
    if (Take(1) != std::string_view("\0", 1) || value.find('\0') != std::string_view::npos) {
        offset_ = std::string_view::npos;
        return {};
    }
    return value;
}

/**
 * @brief Bound allocations using the fixed prefix and required body alignment.
 * @param header Borrowed fixed header.
 * @return Whole frame length or zero on invalid input.
 */
std::size_t FrameSize(std::string_view header) noexcept {
    if (header.size() != 16 || (header[0] != 'l' && header[0] != 'B') || header[3] != 1) {
        return 0;
    }

    /*
     * Limit incoming message storage to the protocol maximum of 128 MiB.
     */
    constexpr unsigned kLimit = 128u << 20;
    Reader             fields(header.substr(4), header[0] == 'B');
    const auto         body   = fields.Word();
    const auto         serial = fields.Word();
    const auto         size   = fields.Word();
    if (!serial || size > kLimit || body > kLimit) {
        return 0;
    }

    /*
     * Only header padding is excluded from both encoded counts.
     */
    const auto total = 16 + ((size + 7u) & ~7u) + body;
    return total <= kLimit ? total : 0;
}

/**
 * @brief Parse routing records, retaining views only into the caller's frame.
 * @param bytes Borrowed frame beginning at the byte-order marker.
 * @param reply Output metadata and payload.
 * @return False for an incomplete frame or invalid header record.
 */
bool Parse(std::string_view bytes, Reply& reply) noexcept {
    if (bytes.size() < 16 || FrameSize(bytes.substr(0, 16)) != bytes.size()) {
        return false;
    }
    reply             = {};
    reply.type_       = bytes[1];
    reply.big_endian_ = bytes[0] == 'B';

    /*
     * Header fields start on an eight-byte boundary and may appear in any order.
     */
    Reader     size(bytes.substr(12, 4), reply.big_endian_);
    const auto length = size.Word();
    Reader     fields(bytes.substr(16, length), reply.big_endian_);
    while (fields.More()) {
        /*
         * Header values are variants. Skip integer metadata other than the reply serial.
         */
        const auto code = fields.Take(1, 8);
        const auto type = fields.Text(true);
        if (code.empty()) {
            return false;
        }
        if (type == "u") {
            const auto value = fields.Word();
            if (code.front() == 5) {
                reply.serial_ = value;
            }
            continue;
        }
        if (type != "s" && type != "o" && type != "g") {
            return false;
        }

        /*
         * Retain just the routing fields needed to identify a reply or signal.
         */
        const auto value = fields.Text(type == "g");
        switch (code.front()) {
        case 1: reply.path_ = value; break;
        case 2: reply.interface_ = value; break;
        case 3: reply.member_ = value; break;
        case 7: reply.sender_ = value; break;
        case 8: reply.signature_ = value; break;
        }
    }
    reply.body_ = bytes.substr(16 + ((length + 7u) & ~7u));
    return fields.Done();
}

/**
 * @brief Decode escaped bytes while keeping literal plus signs intact.
 * @param encoded Socket address or URI path.
 * @return Owned native bytes, empty for invalid escaping.
 * @throws std::bad_alloc If the decoded path cannot be allocated.
 */
std::string Decode(std::string_view encoded) {
    /*
     * Decoding only shrinks the string. Reserve once for the entire path.
     */
    std::string decoded;
    decoded.reserve(encoded.size());
    while (!encoded.empty()) {
        /*
         * A percent sign must consume exactly two hexadecimal digits.
         */
        unsigned char byte = encoded.front();
        encoded.remove_prefix(1);
        if (byte == '%') {
            if (encoded.size() < 2) {
                return {};
            }
            const auto end = encoded.data() + 2;
            if (std::from_chars(encoded.data(), end, byte, 16).ptr != end) {
                return {};
            }
            encoded.remove_prefix(2);
        }
        if (!byte) {
            return {};
        }
        decoded.push_back(static_cast<char>(byte));
    }
    return decoded;
}

/**
 * @brief Convert a successful local URI array atomically.
 * @param reply Matched FileChooser response.
 * @return All paths, cancellation or one protocol or access error.
 * @throws std::bad_alloc If the output collection cannot be allocated.
 */
Selection ReadSelection(const Reply& reply) {
    if (reply.signature_ != "ua{sv}") {
        return Fail(std::errc::protocol_error);
    }

    /*
     * Response status 1 denotes explicit cancellation. Other nonzero codes mean failure.
     */
    Reader     data(reply.body_, reply.big_endian_);
    const auto status = data.Word();
    if (status != 0) {
        return Fail(status == 1 ? std::errc::operation_canceled : std::errc::io_error);
    }

    /*
     * Read each dictionary entry by type. Optional metadata may precede the URI array.
     */
    const auto length = data.Word();
    Reader     entries(data.Take(length, 8), reply.big_endian_);
    if (!data.Done()) {
        return Fail(std::errc::protocol_error);
    }

    /*
     * Once decoded, each path owns its bytes independently of the session buffer.
     */
    std::vector<std::filesystem::path> paths;
    while (entries.More()) {
        static_cast<void>(entries.Take(0, 8));

        /*
         * The portal may echo a filter or choices even when none were requested.
         */
        const auto key  = entries.Text();
        const auto type = entries.Text(true);
        if (key != "uris") {
            if (type == "(sa(us))") {
                static_cast<void>(entries.Take(0, 8));
                static_cast<void>(entries.Text());
                static_cast<void>(entries.Take(entries.Word(), 8));
            } else if (type == "a(ss)") {
                static_cast<void>(entries.Take(entries.Word(), 8));
            } else if (type == "b" || type == "u") {
                static_cast<void>(entries.Word());
            } else if (type == "s") {
                static_cast<void>(entries.Text());
            } else {
                return Fail(std::errc::protocol_error);
            }
            continue;
        }
        if (type != "as" || !paths.empty()) {
            return Fail(std::errc::protocol_error);
        }

        /*
         * Only local file URIs have direct filesystem semantics.
         */
        Reader uris(entries.Take(entries.Word(), 4), reply.big_endian_);
        while (uris.More()) {
            std::string_view uri = uris.Text();
            if (uri.starts_with("file://localhost/")) {
                uri.remove_prefix(16);
            } else if (uri.starts_with("file:///")) {
                uri.remove_prefix(7);
            } else {
                return Fail(std::errc::operation_not_supported);
            }

            /*
             * Reject unescaped fragments and queries instead of silently changing the path.
             */
            auto path = Decode(uri);
            if (path.empty() || uri.find_first_of("?#") != std::string_view::npos) {
                return Fail(std::errc::protocol_error);
            }
            paths.emplace_back(std::move(path));
        }
        if (!uris.Done()) {
            return Fail(std::errc::protocol_error);
        }
    }
    if (!entries.Done() || paths.empty()) {
        return Fail(std::errc::protocol_error);
    }
    return Selection::Success(std::move(paths));
}

}
