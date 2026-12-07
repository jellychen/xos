/**
 * @file factories.cc
 * @brief Native factory overloads for opaque symmetric keys.
 */

#include "factories.h"

#include "detail/key-access.h"

namespace XOS::Crypto {

/**
 * @brief Initializes HMAC directly from the managed secret key.
 * @param algorithm Digest algorithm.
 * @param key Symmetric key object.
 * @return Active HMAC.
 */
Hmac CreateHmac(std::string_view algorithm, const KeyObject& key) {
    return Hmac(algorithm, Detail::KeyAccess::Secret(key));
}

/**
 * @brief Initializes encryption directly from the managed secret key.
 * @param algorithm Cipher name.
 * @param key Symmetric key object.
 * @param iv Initialization vector.
 * @param tagLength Optional authentication tag size.
 * @return Active cipher.
 */
Cipheriv CreateCipheriv(
    std::string_view           algorithm,
    const KeyObject&           key,
    ByteView                   iv,
    std::optional<std::size_t> tagLength) {
    return Cipheriv(algorithm, Detail::KeyAccess::Secret(key), iv, tagLength);
}

/**
 * @brief Initializes decryption directly from the managed secret key.
 * @param algorithm Cipher name.
 * @param key Symmetric key object.
 * @param iv Initialization vector.
 * @param tagLength Optional authentication tag size.
 * @return Active decipher.
 */
Decipheriv CreateDecipheriv(
    std::string_view           algorithm,
    const KeyObject&           key,
    ByteView                   iv,
    std::optional<std::size_t> tagLength) {
    return Decipheriv(algorithm, Detail::KeyAccess::Secret(key), iv, tagLength);
}

}  // namespace XOS::Crypto
