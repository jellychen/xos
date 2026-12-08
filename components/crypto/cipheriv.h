/**
 * @file cipheriv.h
 * @brief Stateful encryption using an explicit IV.
 */

#ifndef XOS_CRYPTO_CIPHERIV_H
#define XOS_CRYPTO_CIPHERIV_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_CIPHER
#include "cipher-context.h"

namespace XOS::Crypto {

/**
 * @brief Encrypts one message. Use from one thread at a time.
 */
class Cipheriv {
public:

    /**
     * @brief Creates a cipher using supplied key material and IV.
     * @param algorithm OpenSSL cipher name.
     * @param key Key bytes.
     * @param iv IV bytes, empty for modes without an IV.
     * @param tagLength Expected AEAD tag length, in bytes.
     */
    Cipheriv(
        std::string_view           algorithm,
        ByteView                   key,
        ByteView                   iv,
        std::optional<std::size_t> tagLength = {})
        : context_(true, algorithm, key, iv, tagLength) {
    }

    /**
     * @brief Encrypts another message fragment.
     * @param data Plaintext.
     * @return Newly produced ciphertext.
     */
    [[nodiscard]] Bytes Update(ByteView data) {
        return context_.Update(data);
    }

    /**
     * @brief Reports the output capacity required for one update.
     * @param inputSize Next fragment length in bytes.
     * @return Required destination capacity, including any block headroom.
     */
    [[nodiscard]] std::size_t UpdateBufferSize(std::size_t inputSize) const {
        return context_.UpdateBufferSize(inputSize);
    }

    /**
     * @brief Writes the next fragment's ciphertext into caller-owned storage.
     * @param data Input fragment.
     * @param output Nonoverlapping destination with capacity of UpdateBufferSize(data.size()).
     * @return Number of bytes written at the start of output.
     * @throws std::length_error If the buffer is too small. The input can be retried.
     * @throws std::invalid_argument If the input overlaps the writable region.
     */
    [[nodiscard]] std::size_t UpdateInto(ByteView data, std::span<std::uint8_t> output) {
        return context_.UpdateInto(data, output);
    }

    /**
     * @brief Finalizes encryption.
     * @return Remaining ciphertext.
     */
    [[nodiscard]] Bytes Final() {
        return context_.Final();
    }

    /**
     * @brief Sets whether the cipher uses PKCS padding.
     * @param enabled True to enable padding.
     * @return This cipher.
     */
    Cipheriv& SetAutoPadding(bool enabled = true) {
        context_.SetAutoPadding(enabled);
        return *this;
    }

    /**
     * @brief Authenticates associated data before encrypting the payload.
     * @param data Associated data.
     * @param plaintextLength Whole message length, required for CCM.
     * @return This cipher.
     */
    Cipheriv& SetAAD(ByteView data, std::optional<std::size_t> plaintextLength = {}) {
        context_.SetAAD(data, plaintextLength);
        return *this;
    }

    /**
     * @brief Returns the tag after successful AEAD encryption.
     * @return Authentication tag bytes.
     */
    [[nodiscard]] Bytes GetAuthTag() const {
        return context_.GetAuthTag();
    }

private:

    Detail::CipherContext context_;  // Encryption state.
};

}  // namespace XOS::Crypto
#endif

#endif
