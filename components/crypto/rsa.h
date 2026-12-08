/**
 * @file rsa.h
 * @brief RSA encryption, decryption, signing primitive and message recovery.
 */

#ifndef XOS_CRYPTO_RSA_H
#define XOS_CRYPTO_RSA_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_RSA_CIPHER
#include "key-object.h"
#include "rsa-options.h"

namespace XOS::Crypto {

inline constexpr int kRsaPkcs1Padding         = 1;
inline constexpr int kRsaNoPadding            = 3;
inline constexpr int kRsaPkcs1OaepPadding     = 4;
inline constexpr int kRsaPkcs1PssPadding      = 6;
inline constexpr int kRsaPssSaltLengthDigest  = -1;
inline constexpr int kRsaPssSaltLengthAuto    = -2;
inline constexpr int kRsaPssSaltLengthMaxSign = -2;

/**
 * @brief Encrypts with an RSA public key using OAEP by default.
 * @param key Public or private RSA key.
 * @param data Plaintext.
 * @param options Padding options.
 * @return Ciphertext.
 */
[[nodiscard]] Bytes
PublicEncrypt(const KeyObject& key, ByteView data, const RsaOptions& options = {});

/**
 * @brief Decrypts with an RSA private key using OAEP by default.
 * @param key Private RSA key.
 * @param data Ciphertext.
 * @param options Padding options.
 * @return Plaintext.
 */
[[nodiscard]] Bytes
PrivateDecrypt(const KeyObject& key, ByteView data, const RsaOptions& options = {});

/**
 * @brief Applies the legacy RSA private-key operation.
 * @param key Private RSA key.
 * @param data Message bytes.
 * @param padding PKCS#1 v1.5 signature padding or raw RSA.
 * @return Transformed bytes.
 */
[[nodiscard]] Bytes
PrivateEncrypt(const KeyObject& key, ByteView data, int padding = kRsaPkcs1Padding);

/**
 * @brief Recovers the input to the legacy RSA private-key operation.
 * @param key Public or private RSA key.
 * @param data Transformed message bytes.
 * @param padding PKCS#1 v1.5 signature padding or raw RSA.
 * @return Recovered bytes.
 */
[[nodiscard]] Bytes
PublicDecrypt(const KeyObject& key, ByteView data, int padding = kRsaPkcs1Padding);

}  // namespace XOS::Crypto
#endif

#endif
