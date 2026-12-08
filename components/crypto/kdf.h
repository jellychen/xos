/**
 * @file kdf.h
 * @brief Key derivation APIs.
 */

#ifndef XOS_CRYPTO_KDF_H
#define XOS_CRYPTO_KDF_H

#include "crypto-features.h"

#include "argon2-parameters.h"
#include "scrypt-options.h"

namespace XOS::Crypto {

#if XOS_CRYPTO_HAS_PBKDF2
/**
 * @brief Derives a key using PBKDF2 with the specified digest.
 * @param password Password bytes.
 * @param salt Salt bytes.
 * @param iterations Positive iteration count.
 * @param length Output length in bytes.
 * @param digest OpenSSL digest name.
 * @return Derived key.
 */
[[nodiscard]] Bytes Pbkdf2Sync(
    ByteView         password,
    ByteView         salt,
    int              iterations,
    std::size_t      length,
    std::string_view digest);
#endif

#if XOS_CRYPTO_HAS_HKDF
/**
 * @brief Extracts and expands key material using RFC 5869 HKDF.
 * @param digest OpenSSL digest name.
 * @param key Input keying material.
 * @param salt Optional salt.
 * @param info Context, up to 1024 bytes.
 * @param length Output length in bytes.
 * @return Derived key.
 */
[[nodiscard]] Bytes
HkdfSync(std::string_view digest, ByteView key, ByteView salt, ByteView info, std::size_t length);
#endif

#if XOS_CRYPTO_HAS_SCRYPT
/**
 * @brief Derives a key using RFC 7914 scrypt.
 * @param password Password bytes.
 * @param salt Salt bytes.
 * @param length Requested size in bytes.
 * @param options Cost and memory parameters.
 * @return Derived key.
 */
[[nodiscard]] Bytes
ScryptSync(ByteView password, ByteView salt, std::size_t length, const ScryptOptions& options = {});
#endif

#if XOS_CRYPTO_HAS_ARGON2
/**
 * @brief Derives a key using Argon2 version 1.3.
 * @param algorithm argon2d, argon2i, or argon2id.
 * @param parameters Input and cost parameters.
 * @return Derived tag.
 */
[[nodiscard]] Bytes Argon2Sync(std::string_view algorithm, const Argon2Parameters& parameters);
#endif

}  // namespace XOS::Crypto

#endif
