/**
 * @file aead.h
 * @brief Single-message authenticated encryption and decryption.
 */

#ifndef XOS_CRYPTO_AEAD_H
#define XOS_CRYPTO_AEAD_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_CIPHER
#include "bytes.h"

namespace XOS::Crypto {

/**
 * @brief Owns the ciphertext and its detached authentication tag.
 */
struct AeadCiphertext {
    Bytes ciphertext_;  // Encrypted message bytes.
    Bytes tag_;         // Authentication tag to send with the ciphertext.
};

/**
 * @brief Encrypts one message with an authenticated cipher.
 * @param algorithm OpenSSL AEAD cipher name.
 * @param key Secret key bytes.
 * @param iv Nonce in the selected cipher's format. The caller manages uniqueness.
 * @param plaintext Message bytes.
 * @param aad Associated data, or an empty span if absent.
 * @param tagLength Expected tag length in bytes. Use the same length for decryption.
 * @return Ciphertext and detached authentication tag.
 * @throws std::invalid_argument If the cipher or selected options are incompatible with AEAD.
 */
[[nodiscard]] AeadCiphertext EncryptAead(
    std::string_view algorithm,
    ByteView         key,
    ByteView         iv,
    ByteView         plaintext,
    ByteView         aad       = {},
    std::size_t      tagLength = 16);

/**
 * @brief Decrypts one message and releases plaintext only after the tag is verified.
 * @param algorithm OpenSSL AEAD cipher name.
 * @param key Secret key bytes.
 * @param iv Nonce used for encryption.
 * @param ciphertext Encrypted message bytes.
 * @param tag Received authentication tag.
 * @param aad Associated data used for encryption.
 * @param tagLength Expected tag length in bytes, set from the protocol rather than the input.
 * @return Authenticated plaintext.
 * @throws std::invalid_argument If the tag length differs from the selected length.
 * @throws std::runtime_error If authentication or the provider operation fails.
 */
[[nodiscard]] Bytes DecryptAead(
    std::string_view algorithm,
    ByteView         key,
    ByteView         iv,
    ByteView         ciphertext,
    ByteView         tag,
    ByteView         aad       = {},
    std::size_t      tagLength = 16);

}  // namespace XOS::Crypto
#endif

#endif
