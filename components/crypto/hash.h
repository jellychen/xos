/**
 * @file hash.h
 * @brief Incremental and one-shot digests.
 */

#ifndef XOS_CRYPTO_HASH_H
#define XOS_CRYPTO_HASH_H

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
     * @brief Copies the current state so the two digests can diverge.
     * @param outputLength Override XOF output length for the copy.
     * @return Independent digest.
     */
    [[nodiscard]] Hash Copy(std::optional<std::size_t> outputLength = {}) const;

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

}  // namespace XOS::Crypto

#endif
