/**
 * @file signature.h
 * @brief One-shot and prehashed signature operations.
 */

#ifndef XOS_CRYPTO_SIGNATURE_H
#define XOS_CRYPTO_SIGNATURE_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_SIGNATURE
#include "key-object.h"
#include "signature-options.h"

namespace XOS::Crypto {

/**
 * @brief Signs a complete message.
 * @param algorithm Digest name, or empty for pure EdDSA and ML-DSA.
 * @param data Message.
 * @param key Signing private key.
 * @param options RSA or DSA signature options.
 * @return Encoded signature.
 */
[[nodiscard]] Bytes SignData(
    std::string_view        algorithm,
    ByteView                data,
    const KeyObject&        key,
    const SignatureOptions& options = {});

/**
 * @brief Checks an encoded signature against a complete message.
 * @param algorithm Digest name, or empty for pure EdDSA and ML-DSA.
 * @param data Message.
 * @param key Verification public or private key.
 * @param signature Encoded signature.
 * @param options RSA or DSA signature options.
 * @return True when the signature is valid.
 */
[[nodiscard]] bool VerifyData(
    std::string_view        algorithm,
    ByteView                data,
    const KeyObject&        key,
    ByteView                signature,
    const SignatureOptions& options = {});

#if XOS_CRYPTO_HAS_HASH
namespace Detail {

/**
 * @brief Signs an already finalized digest.
 * @param algorithm Digest name.
 * @param digest Final digest bytes.
 * @param key Private signing key.
 * @param options Padding and signature format.
 * @return Encoded signature.
 */
[[nodiscard]] Bytes SignDigest(
    std::string_view        algorithm,
    ByteView                digest,
    const KeyObject&        key,
    const SignatureOptions& options);

/**
 * @brief Verifies a signature against an already finalized digest.
 * @param algorithm Digest name.
 * @param digest Final digest bytes.
 * @param key Verification key.
 * @param signature Encoded signature.
 * @param options Padding and signature format.
 * @return True for a valid signature.
 */
[[nodiscard]] bool VerifyDigest(
    std::string_view        algorithm,
    ByteView                digest,
    const KeyObject&        key,
    ByteView                signature,
    const SignatureOptions& options);

}  // namespace Detail
#endif

}  // namespace XOS::Crypto
#endif

#endif
