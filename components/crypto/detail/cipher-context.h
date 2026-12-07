/**
 * @file cipher-context.h
 * @brief Shared state machine for encryption and decryption.
 */

#ifndef XOS_CRYPTO_DETAIL_CIPHER_CONTEXT_H
#define XOS_CRYPTO_DETAIL_CIPHER_CONTEXT_H

#include "../bytes.h"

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
