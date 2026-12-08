/**
 * @file aead.cc
 * @brief Authenticated single-message cipher operations.
 */

#include "aead.h"

#include "cipheriv.h"
#include "decipheriv.h"

#include <stdexcept>
#include <utility>

#include <openssl/crypto.h>

namespace XOS::Crypto {

namespace {

/**
 * @brief Clears temporary plaintext before its buffer is released.
 * @param bytes Writable plaintext bytes.
 */
void ClearPlaintext(Bytes& bytes) noexcept {
    if (!bytes.empty()) {
        OPENSSL_cleanse(bytes.data(), bytes.size());
    }
}

}  // namespace

/**
 * @brief Runs one AEAD encryption and returns the tag after finalization.
 * @param algorithm OpenSSL AEAD cipher name.
 * @param key Secret key bytes.
 * @param iv Nonce supplied by the caller.
 * @param plaintext Message bytes.
 * @param aad Associated data bytes.
 * @param tagLength Selected tag length in bytes.
 * @return Ciphertext and detached tag.
 */
AeadCiphertext EncryptAead(
    std::string_view algorithm,
    ByteView         key,
    ByteView         iv,
    ByteView         plaintext,
    ByteView         aad,
    std::size_t      tagLength) {
    Cipheriv cipher(algorithm, key, iv, tagLength);
    if (!aad.empty()) {
        cipher.SetAAD(aad, plaintext.size());
    }
    auto       ciphertext = cipher.Update(plaintext);
    const auto tail       = cipher.Final();
    ciphertext.insert(ciphertext.end(), tail.begin(), tail.end());
    return {std::move(ciphertext), cipher.GetAuthTag()};
}

/**
 * @brief Verifies the tag before exposing any of the resulting plaintext.
 * @param algorithm OpenSSL AEAD cipher name.
 * @param key Secret key bytes.
 * @param iv Nonce used for encryption.
 * @param ciphertext Encrypted message bytes.
 * @param tag Received tag.
 * @param aad Associated data bytes.
 * @param tagLength Protocol-selected tag length in bytes.
 * @return Authenticated plaintext bytes.
 */
Bytes DecryptAead(
    std::string_view algorithm,
    ByteView         key,
    ByteView         iv,
    ByteView         ciphertext,
    ByteView         tag,
    ByteView         aad,
    std::size_t      tagLength) {
    if (tag.size() != tagLength) {
        throw std::invalid_argument("unexpected AEAD tag length");
    }
    Decipheriv decipher(algorithm, key, iv, tagLength);
    decipher.SetAuthTag(tag);
    if (!aad.empty()) {
        decipher.SetAAD(aad, ciphertext.size());
    }
    auto  plaintext = decipher.Update(ciphertext);
    Bytes tail;
    try {
        tail = decipher.Final();
        plaintext.insert(plaintext.end(), tail.begin(), tail.end());
    } catch (...) {
        // An update may produce plaintext before the provider verifies the tag.
        ClearPlaintext(plaintext);
        ClearPlaintext(tail);
        throw;
    }
    ClearPlaintext(tail);
    return plaintext;
}

}  // namespace XOS::Crypto
