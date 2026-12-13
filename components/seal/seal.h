/**
 * @file seal.h
 * @brief Detached signatures for arbitrary binaries. Calls borrow inputs synchronously
 * and may run concurrently with stable inputs and independent keys.
 */

#ifndef XOS_SEAL_SEAL_H
#define XOS_SEAL_SEAL_H

#include "../crypto/key-pair.h"

#include <cstddef>
#include <filesystem>

namespace XOS::Seal {

/**
 * @brief Native file name borrowed for the duration of each synchronous call.
 */
using Path = std::filesystem::path;

/**
 * @brief Size in bytes of one raw RSA-3072 signature without framing or text encoding.
 */
inline constexpr std::size_t kSignatureSize = 384;

/**
 * @brief Creates a new unencrypted PEM pair in a trusted directory.
 * @param privateKey Private PKCS#8 PEM path.
 * @param publicKey Trusted public SPKI PEM path.
 * @throws std::exception On invalid input, existing output, I/O or cryptographic failure.
 */
void GenerateKeyPair(const Path& privateKey, const Path& publicKey);

/**
 * @brief Creates an adjacent .sig file without changing the input.
 * @param file Input file path.
 * @param privateKey Private PKCS#8 PEM path.
 * @throws std::exception On input, signing or output failure.
 */
void SignFile(const Path& file, const Path& privateKey);

/**
 * @brief Checks the supplied binary signature using a public key held by the host.
 * @param file Input file path.
 * @param key Trusted RSA-3072 public key borrowed for this call.
 * @param signature Explicit path to the raw binary signature.
 * @return True only if the signature matches. All failures return false.
 */
[[nodiscard]] bool
VerifyFile(const Path& file, const Crypto::KeyObject& key, const Path& signature) noexcept;

/**
 * @brief Signs any file into a separate raw signature.
 * @param file Input file path.
 * @param privateKey Private PKCS#8 PEM path.
 * @param signature Detached signature path.
 * @throws std::exception On invalid input, existing output, I/O or cryptographic failure.
 */
void SignFile(const Path& file, const Path& privateKey, const Path& signature);

/**
 * @brief Checks a detached signature against the full file.
 * @param file Input file path.
 * @param publicKey Trusted public SPKI PEM path.
 * @param signature Detached signature path.
 * @return True on success. Any failure returns false.
 */
[[nodiscard]] bool
VerifyFile(const Path& file, const Path& publicKey, const Path& signature) noexcept;

/**
 * @brief Creates a fresh RSA-3072 pair for detached signatures.
 * @return Owned public and private keys.
 * @throws std::exception On allocation or provider failure.
 */
[[nodiscard]] Crypto::KeyPair GenerateKeyPair();

/**
 * @brief Signs the complete byte sequence with RSA-PSS and SHA-256.
 * @param data Binary input, possibly empty.
 * @param key Trusted RSA-3072 private key.
 * @return Owned raw signature bytes.
 * @throws std::exception On invalid key, allocation or provider failure.
 */
[[nodiscard]] Crypto::Bytes Sign(Crypto::ByteView data, const Crypto::KeyObject& key);

/**
 * @brief Verifies the complete byte sequence with RSA-PSS and SHA-256.
 * @param data Binary input, possibly empty.
 * @param key Trusted RSA-3072 public key.
 * @param signature Raw detached signature bytes.
 * @return True only for a matching signature.
 * @throws std::exception On invalid key, allocation or provider failure.
 */
[[nodiscard]] bool
Verify(Crypto::ByteView data, const Crypto::KeyObject& key, Crypto::ByteView signature);

/**
 * @brief Signs the complete file in bounded chunks with RSA-PSS and SHA-256.
 * @param path Binary input path.
 * @param key Trusted RSA-3072 private key.
 * @return Owned raw signature bytes.
 * @throws std::exception On invalid key, file error, allocation or provider failure.
 */
[[nodiscard]] Crypto::Bytes SignFile(
    const std::filesystem::path& path,
    const Crypto::KeyObject&     key);

/**
 * @brief Verifies the complete file in bounded chunks with RSA-PSS and SHA-256.
 * @param path Binary input path.
 * @param key Trusted RSA-3072 public key.
 * @param signature Raw detached signature bytes.
 * @return True only for a matching signature.
 * @throws std::exception On invalid key, file error, allocation or provider failure.
 */
[[nodiscard]] bool VerifyFile(
    const std::filesystem::path& path,
    const Crypto::KeyObject&     key,
    Crypto::ByteView             signature);

}

#endif
