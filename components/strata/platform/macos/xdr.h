/**
 * @file xdr.h
 * @brief Bounded XDR cursor for the local NFSv3 mount transport.
 */

#ifndef STRATA_PLATFORM_MACOS_XDR_H
#define STRATA_PLATFORM_MACOS_XDR_H

#include <arpa/inet.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace XOS::Strata::Platform {

/**
 * @brief Read one borrowed RPC record and append replies to reusable storage.
 */
class Xdr {
public:

    /**
     * @brief Bind a complete request to its independent reply buffer.
     * @param input Received record bytes without a transport header.
     * @param output Storage owned by the calling session, initially empty.
     */
    Xdr(std::string_view input, std::string& output) : input_(input), output_(output) {
    }

    /**
     * @brief Consume a padded field only if the full range is available.
     * @param length Unpadded byte count, at most one 32-bit XDR length.
     * @return Borrowed bytes or an empty range after a decoding failure.
     */
    std::string_view Take(std::uint32_t length) {
        const auto padded = (static_cast<std::size_t>(length) + 3) & ~std::size_t(3);
        if (padded > input_.size()) {
            valid_ = false;
            return {};
        }
        auto bytes = input_.substr(0, length);
        input_.remove_prefix(padded);
        return bytes;
    }

    /**
     * @brief Decode one big-endian word without assuming alignment.
     * @return The next unsigned integer or zero on error.
     */
    std::uint32_t Word() {
        auto          bytes = Take(4);
        std::uint32_t value = 0;
        if (valid_) {
            std::memcpy(&value, bytes.data(), 4);
        }
        return ntohl(value);
    }

    /**
     * @brief Decode a 64-bit offset, length or opaque identifier.
     * @return The next unsigned integer or zero on error.
     */
    std::uint64_t Wide() {
        auto high = static_cast<std::uint64_t>(Word()) << 32;
        return high | Word();
    }

    /**
     * @brief Decode a variable length XDR field.
     * @return Borrowed view valid until the request is released.
     */
    std::string_view Opaque() {
        return Take(Word());
    }

    /**
     * @brief Require exact decoding before a request can mutate the filesystem.
     * @return True only if the complete record has been consumed without errors.
     */
    bool Done() const noexcept {
        return valid_ && input_.empty();
    }

    /**
     * @brief Append one XDR word.
     * @param value Host-order number.
     */
    void Put(std::uint32_t value) {
        auto encoded = htonl(value);
        output_.append(reinterpret_cast<const char*>(&encoded), 4);
    }

    /**
     * @brief Append a 64-bit XDR number.
     * @param value Host-order number.
     */
    void PutWide(std::uint64_t value) {
        Put(static_cast<std::uint32_t>(value >> 32));
        Put(static_cast<std::uint32_t>(value));
    }

    /**
     * @brief Append an XDR string including its length and padding.
     * @param bytes Unpadded bytes to copy.
     */
    void PutBytes(std::string_view bytes) {
        Put(static_cast<std::uint32_t>(bytes.size()));
        output_.append(bytes);
        output_.append((4 - bytes.size() % 4) % 4, '\0');
    }

    /**
     * @brief Sticky input validity, including truncated opaque fields.
     */
    bool valid_ = true;

private:

    /**
     * @brief Remaining input and separate output owned by the transport.
     */
    std::string_view input_;
    std::string&     output_;
};

}

#endif
