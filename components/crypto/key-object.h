/**
 * @file key-object.h
 * @brief Immutable handles to secret, public and private keys.
 */

#ifndef XOS_CRYPTO_KEY_OBJECT_H
#define XOS_CRYPTO_KEY_OBJECT_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_BACKEND

#include "asymmetric-key-details.h"
#include "bytes.h"

#include <memory>
#include <string>

namespace XOS::Crypto {

namespace Detail {
class KeyAccess;
}

/**
 * @brief Key object categories exposed by the native API.
 */
enum class KeyType {
    SECRET,   // Symmetric bytes.
    PUBLIC,   // Asymmetric public material only.
    PRIVATE,  // Asymmetric private and any associated public material.
};

/**
 * @brief Shares an immutable key. Separate operations may use copies on different threads.
 */
class KeyObject {
public:

    /**
     * @brief Identifies the key category.
     * @return Secret, public or private.
     */
    [[nodiscard]] KeyType Type() const noexcept;

    /**
     * @brief Looks up the Node-style algorithm name.
     * @return Lowercase asymmetric algorithm name, or an empty string for a secret key.
     */
    [[nodiscard]] std::string AsymmetricKeyType() const;

    /**
     * @brief Inspects metadata for the underlying asymmetric algorithm.
     * @return Family-specific metadata, or no value for a secret key.
     */
    [[nodiscard]] std::optional<AsymmetricKeyDetails> GetAsymmetricKeyDetails() const;

    /**
     * @brief Gets the size of a symmetric key.
     * @return Size in bytes, or zero for an asymmetric key.
     */
    [[nodiscard]] std::size_t SymmetricKeySize() const noexcept;

    /**
     * @brief Compares complete key material for a matching key category.
     * @param other Key to compare.
     * @return True when both objects represent the same key material.
     */
    [[nodiscard]] bool Equals(const KeyObject& other) const;

    /**
     * @brief Exports raw secret bytes or an encoded asymmetric key.
     * @param format PEM, DER, RAW, raw-public or raw-private. Omit for a secret key.
     *     The explicit raw formats require provider support for the requested key material.
     * @param type Optional OpenSSL structure, such as pkcs1, pkcs8, spki or sec1.
     * @param cipher Optional password encryption cipher for a private key.
     * @param passphrase Password bytes when using cipher.
     * @return Owned key material. The caller controls its subsequent lifetime.
     */
    [[nodiscard]] Bytes Export(
        std::string_view format     = {},
        std::string_view type       = {},
        std::string_view cipher     = {},
        ByteView         passphrase = {}) const;

private:

    friend class Detail::KeyAccess;
    struct State;

    /**
     * @brief Shares initialized state with subsequent copies.
     * @param state Full immutable key state.
     */
    explicit KeyObject(std::shared_ptr<const State> state) noexcept;

    std::shared_ptr<const State> state_;  // Keeps key material alive across copies.
};

/**
 * @brief Copies secret key bytes into an owned key handle.
 * @param key May be empty.
 * @return Symmetric key object.
 */
[[nodiscard]] KeyObject CreateSecretKey(ByteView key);

/**
 * @brief Decodes a private key or loads a raw private key of a named type.
 * @param key Encoded private key.
 * @param format PEM, DER, RAW or raw-private.
 * @param type Optional encoding structure for PEM/DER, or the algorithm for raw input.
 * @param passphrase Password bytes for encrypted private keys.
 * @return Private key object.
 */
[[nodiscard]] KeyObject CreatePrivateKey(
    ByteView         key,
    std::string_view format     = "PEM",
    std::string_view type       = {},
    ByteView         passphrase = {});

/**
 * @brief Decodes a public key or extracts a public key from a private key or certificate.
 * @param key Encoded key material.
 * @param format PEM, DER, RAW or raw-public.
 * @param type Optional encoding structure for PEM/DER, or the algorithm for raw input.
 * @param passphrase Password bytes if decoding a private key.
 * @return Public-only key object.
 */
[[nodiscard]] KeyObject CreatePublicKey(
    ByteView         key,
    std::string_view format     = "PEM",
    std::string_view type       = {},
    ByteView         passphrase = {});

/**
 * @brief Derives an independent public-only key.
 * @param key Private or public asymmetric key.
 * @return Public-only key object.
 */
[[nodiscard]] KeyObject CreatePublicKey(const KeyObject& key);

/**
 * @brief Generates a symmetric key of a supported Node.js key type.
 * @param type aes or hmac.
 * @param bits Key length in bits.
 * @return Symmetric key object.
 */
[[nodiscard]] KeyObject GenerateKeySync(std::string_view type, std::size_t bits);

}  // namespace XOS::Crypto

#endif  // XOS_CRYPTO_HAS_BACKEND

#endif
