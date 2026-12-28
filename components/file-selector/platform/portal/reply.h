/**
 * @file reply.h
 * @brief Reads the bounded subset of D-Bus used by FileChooser replies.
 */

#ifndef XOS_FILE_SELECTOR_PLATFORM_PORTAL_REPLY_H
#define XOS_FILE_SELECTOR_PLATFORM_PORTAL_REPLY_H

#include "../native.h"

namespace XOS::FileSelector::Detail::Portal {

/**
 * @brief Borrow a complete aligned message region. Malformed input stops further reads.
 */
class Reader {
public:

    /**
     * @brief Start at a message, header array or aligned container boundary.
     * @param bytes Region that outlives all returned views.
     * @param bigEndian True for D-Bus messages with a 'B' byte-order marker.
     */
    explicit Reader(std::string_view bytes, bool bigEndian) noexcept
        : bytes_(bytes), big_endian_(bigEndian) {
    }

    /**
     * @brief Check for another field without reading past a malformed value.
     * @return True if valid unread bytes remain.
     */
    [[nodiscard]] bool More() const noexcept {
        return offset_ < bytes_.size();
    }

    /**
     * @brief Check for exact consumption of a region.
     * @return False for trailing data or an earlier out-of-bounds read.
     */
    [[nodiscard]] bool Done() const noexcept {
        return offset_ == bytes_.size();
    }

    /**
     * @brief Consume an aligned byte range.
     * @param count Requested byte count.
     * @param alignment Required alignment of 1, 4 or 8 bytes.
     * @return A borrowed slice, empty on failure.
     */
    [[nodiscard]] std::string_view Take(std::size_t count, std::size_t alignment = 1) noexcept;

    /**
     * @brief Consume a 32-bit word.
     * @return Unsigned value, or zero with the reader invalidated on failure.
     */
    [[nodiscard]] unsigned Word() noexcept;

    /**
     * @brief Consume a NUL-terminated D-Bus string.
     * @param signature Select a one-byte length for a signature.
     * @return Borrowed content without the terminator, empty on failure.
     */
    [[nodiscard]] std::string_view Text(bool signature = false) noexcept;

private:

    /**
     * @brief Borrowed encoded storage, its byte order and cursor or error sentinel.
     */
    std::string_view bytes_;
    bool             big_endian_;
    std::size_t      offset_ = 0;
};

/**
 * @brief Parsed routing fields and a borrowed message body, valid until the next receive.
 */
struct Reply {
    /**
     * @brief Message type, byte order and correlated request serial.
     */
    char     type_       = 0;
    bool     big_endian_ = false;
    unsigned serial_     = 0;

    /**
     * @brief Object path, interface, member, sender and body type sequence.
     */
    std::string_view path_;
    std::string_view interface_;
    std::string_view member_;
    std::string_view sender_;
    std::string_view signature_;

    /**
     * @brief Payload excluding the header and alignment padding.
     */
    std::string_view body_;
};

/**
 * @brief Compute the complete frame size before receiving variable-length data.
 * @param header First 16 bytes of the message.
 * @return Total byte count or zero for invalid or oversized frames.
 */
[[nodiscard]] std::size_t FrameSize(std::string_view header) noexcept;

/**
 * @brief Read routing metadata without copying the frame.
 * @param bytes Complete frame borrowed for the lifetime of the reply.
 * @param reply Output reset before parsing.
 * @return True for a well-framed message with supported header fields.
 */
[[nodiscard]] bool Parse(std::string_view bytes, Reply& reply) noexcept;

/**
 * @brief Decode a percent-escaped socket address or path, rejecting embedded NUL bytes.
 * @param encoded Borrowed escaped bytes.
 * @return Owned bytes, empty on malformed input.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
[[nodiscard]] std::string Decode(std::string_view encoded);

/**
 * @brief Extract local file paths from a request Response signal.
 * @param reply Borrowed, correlated portal signal.
 * @return Owned paths, cancellation or a protocol error.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
[[nodiscard]] Selection ReadSelection(const Reply& reply);

}

#endif
