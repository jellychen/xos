/**
 * @file cipher-context.h
 * @brief Shared state machine for encryption and decryption.
 */

#ifndef XOS_CRYPTO_DETAIL_CIPHER_CONTEXT_H
#define XOS_CRYPTO_DETAIL_CIPHER_CONTEXT_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_CIPHER
#include "bytes.h"

#include <memory>
#include <optional>

namespace XOS::Crypto::Detail {

/**
 * @brief Owns provider and stream state for a single direction.
 */
class CipherContext {
public:

    /**
     * @brief Initializes a cipher for a single message.
     * @param encrypt True to encrypt, false to decrypt.
     * @param algorithm OpenSSL cipher name.
     * @param key Key bytes.
     * @param iv IV bytes.
     * @param tagLength Optional expected tag size.
     */
    CipherContext(
        bool                       encrypt,
        std::string_view           algorithm,
        ByteView                   key,
        ByteView                   iv,
        std::optional<std::size_t> tagLength);
    ~CipherContext();
    CipherContext(CipherContext&&) noexcept;
    CipherContext& operator=(CipherContext&&) noexcept;

    /**
     * @brief Transforms a message fragment.
     * @param data Input message fragment.
     * @return Output produced by this update.
     */
    Bytes Update(ByteView data);

    /**
     * @brief Computes the maximum writable bytes for a payload update.
     * @param inputSize Payload length in bytes.
     * @return Required output capacity.
     */
    [[nodiscard]] std::size_t UpdateBufferSize(std::size_t inputSize) const;

    /**
     * @brief Updates the cipher with separate caller-owned input and output.
     * @param data Payload fragment.
     * @param output Caller-owned destination.
     * @return Number of produced bytes.
     */
    [[nodiscard]] std::size_t UpdateInto(ByteView data, std::span<std::uint8_t> output);

    /**
     * @brief Completes the message and verifies any supplied authentication tag.
     * @return Pending output.
     */
    Bytes Final();

    /**
     * @brief Sets padding before the cipher is finalized.
     * @param enabled True for PKCS block padding.
     */
    void SetAutoPadding(bool enabled);

    /**
     * @brief Adds associated data before any payload.
     * @param data Associated data.
     * @param plaintextLength Required payload length for CCM.
     */
    void SetAAD(ByteView data, std::optional<std::size_t> plaintextLength);

    /**
     * @brief Sets the expected decryption tag once.
     * @param tag Received authentication tag.
     */
    void SetAuthTag(ByteView tag);

    /**
     * @brief Returns the generated encryption tag after successful finalization.
     * @return Copy of the tag.
     */
    Bytes GetAuthTag() const;

private:

    struct State;
    std::unique_ptr<State> state_;

    /**
     * @brief Writes one fragment after the input and destination have been validated.
     * @param data Input fragment.
     * @param output Nonoverlapping and sufficiently large destination.
     * @return Number of produced bytes.
     */
    [[nodiscard]] std::size_t WriteUpdate(ByteView data, std::span<std::uint8_t> output);

    /**
     * @brief Checks state before performing a mutation.
     */
    void RequireActive() const;

    /**
     * @brief Configures the CCM tag and declares the message size.
     * @param length Expected payload size.
     */
    void ConfigureCcm(std::size_t length);
};

}  // namespace XOS::Crypto::Detail
#endif

#endif
