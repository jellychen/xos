/**
 * @file decipheriv.h
 * @brief Stateful decryption using an explicit IV.
 */

#ifndef XOS_CRYPTO_DECIPHERIV_H
#define XOS_CRYPTO_DECIPHERIV_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_CIPHER
#include "cipher-context.h"

namespace XOS::Crypto {

/**
 * @brief Decrypts one message. Treat AEAD output as untrusted until Final succeeds.
 */
class Decipheriv {
public:

    /**
     * @brief Creates a decipher using supplied key material and IV.
     * @param algorithm OpenSSL cipher name.
     * @param key Key bytes.
     * @param iv IV bytes, empty for modes without an IV.
     * @param tagLength Expected AEAD tag length, in bytes.
     */
    Decipheriv(
        std::string_view           algorithm,
        ByteView                   key,
        ByteView                   iv,
        std::optional<std::size_t> tagLength = {})
        : context_(false, algorithm, key, iv, tagLength) {
    }

    /**
     * @brief Decrypts a fragment that may still be unauthenticated.
     * @param data Ciphertext.
     * @return Newly produced plaintext.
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
     * @brief Writes the next fragment's plaintext into caller-owned storage.
     * @details Treat AEAD plaintext as unauthenticated until Final succeeds.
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
     * @brief Verifies authentication and completes decryption.
     * @return Remaining plaintext.
     */
    [[nodiscard]] Bytes Final() {
        return context_.Final();
    }

    /**
     * @brief Sets whether to validate and remove PKCS padding.
     * @param enabled True to enable padding checks.
     * @return This decipher.
     */
    Decipheriv& SetAutoPadding(bool enabled = true) {
        context_.SetAutoPadding(enabled);
        return *this;
    }

    /**
     * @brief Supplies associated data before processing the payload.
     * @param data Associated data.
     * @param plaintextLength Whole message length, required for CCM.
     * @return This decipher.
     */
    Decipheriv& SetAAD(ByteView data, std::optional<std::size_t> plaintextLength = {}) {
        context_.SetAAD(data, plaintextLength);
        return *this;
    }

    /**
     * @brief Supplies the expected authentication tag once.
     * @param tag Received tag.
     * @return This decipher.
     */
    Decipheriv& SetAuthTag(ByteView tag) {
        context_.SetAuthTag(tag);
        return *this;
    }

private:

    Detail::CipherContext context_;  // Decryption state.
};

}  // namespace XOS::Crypto
#endif

#endif
