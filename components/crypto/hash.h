/**
 * @file hash.h
 * @brief Incremental and one-shot digests.
 */

#ifndef XOS_CRYPTO_HASH_H
#define XOS_CRYPTO_HASH_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_HASH
#include "bytes.h"

#include <memory>
#include <optional>

namespace XOS::Crypto {

/**
 * @brief Owns a digest state. Use one thread at a time.
 */
class Hash {
public:

    /**
     * @brief Starts a digest with optional XOF output length in bytes.
     * @param algorithm OpenSSL digest name or alias.
     * @param outputLength Length for SHAKE and other extendable-output digests.
     */
    explicit Hash(std::string_view algorithm, std::optional<std::size_t> outputLength = {});
    ~Hash();
    Hash(Hash&&) noexcept;
    Hash& operator=(Hash&&) noexcept;

    /**
     * @brief Appends binary data.
     * @param data Message fragment.
     * @return This digest.
     */
    Hash& Update(ByteView data);

    /**
     * @brief Starts a new message with the same initialized digest and output length.
     * @details Any unfinalized input is discarded. Use one thread at a time.
     * @return This digest.
     * @throws std::logic_error If this hash has been moved from.
     */
    Hash& Reset();

    /**
     * @brief Reuses this context to digest one complete message into caller-owned storage.
     * @details Discards pending input after validating the destination. The selected algorithm
     * and output length are retained. On success the context is finalized.
     * @param data Complete message to digest.
     * @param output Destination with capacity of at least DigestSize() bytes.
     * @return Bytes written. Remaining destination bytes are untouched.
     * @throws std::logic_error If this hash has been moved from.
     * @throws std::length_error If the buffer is too small. The hash remains unchanged.
     */
    std::size_t ResetAndDigestInto(ByteView data, std::span<std::uint8_t> output);

    /**
     * @brief Copies the current state so the two digests can diverge.
     * @param outputLength Override XOF output length for the copy.
     * @return Independent digest.
     */
    [[nodiscard]] Hash Copy(std::optional<std::size_t> outputLength = {}) const;

    /**
     * @brief Gets the configured digest length in bytes.
     * @return Number of bytes needed for finalization.
     * @throws std::logic_error If this hash has been moved from.
     */
    [[nodiscard]] std::size_t DigestSize() const;

    /**
     * @brief Finalizes the digest into the start of a caller-owned buffer.
     * @param output Destination with capacity of at least DigestSize() bytes.
     * @return Number of bytes written. Remaining bytes are untouched.
     * @throws std::length_error If the buffer is too small. The hash remains active.
     * @throws std::logic_error If this hash has been moved from or finalized.
     */
    std::size_t DigestInto(std::span<std::uint8_t> output);

    /**
     * @brief Finalizes the digest once.
     * @return Raw digest bytes.
     */
    [[nodiscard]] Bytes Digest();

private:

    struct State;

    /**
     * @brief Takes ownership of an existing digest context.
     * @param state Copied digest state.
     */
    explicit Hash(std::unique_ptr<State> state) noexcept;

    std::unique_ptr<State> state_;
};

/**
 * @brief Computes a digest over a single binary message.
 * @param algorithm OpenSSL digest name or alias.
 * @param data Message to hash.
 * @param outputLength Optional XOF length in bytes.
 * @return Raw digest bytes.
 */
[[nodiscard]] Bytes
HashData(std::string_view algorithm, ByteView data, std::optional<std::size_t> outputLength = {});

/**
 * @brief Computes a digest directly into a caller-owned buffer.
 * @param algorithm OpenSSL digest name or alias.
 * @param data Message to hash.
 * @param output Destination with capacity for the digest.
 * @param outputLength Optional XOF length in bytes. The buffer size does not select this length.
 * @return Number of bytes written. Remaining bytes are untouched.
 * @throws std::length_error If the destination cannot hold the requested digest.
 */
std::size_t HashDataInto(
    std::string_view           algorithm,
    ByteView                   data,
    std::span<std::uint8_t>    output,
    std::optional<std::size_t> outputLength = {});

}  // namespace XOS::Crypto
#endif

#endif
