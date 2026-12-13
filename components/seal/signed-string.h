/**
 * @file signed-string.h
 * @brief Self-contained signed text for transport through string interfaces.
 */

#ifndef XOS_SEAL_SIGNED_STRING_H
#define XOS_SEAL_SIGNED_STRING_H

#include "seal.h"

#include <optional>
#include <string>
#include <string_view>

namespace XOS::Seal {

/**
 * @brief Stateless signing and verification of readable, unencrypted messages.
 * @details Call static methods with stable inputs borrowed for one synchronous call.
 * Independent keys may be used concurrently. Use VerifyAndExtract for trusted input.
 */
class SignedString final {
public:

    /**
     * @brief Prevents construction of this static utility.
     */
    SignedString() = delete;

    /**
     * @brief Signs the version and encoded text, preserving all original bytes.
     * @param text Original bytes, possibly empty.
     * @param privateKey Borrowed RSA-3072 private key.
     * @return Owned ASCII token.
     * @throws std::exception On key, allocation or signing failure.
     */
    [[nodiscard]] static std::string Sign(
        std::string_view         text,
        const Crypto::KeyObject& privateKey);

    /**
     * @brief Signs a string with a PEM private key.
     * @param text Original bytes, possibly empty.
     * @param privateKey Private PKCS#8 PEM path.
     * @return Owned ASCII token.
     * @throws std::exception On key, allocation or signing failure.
     */
    [[nodiscard]] static std::string Sign(std::string_view text, const Path& privateKey);

    /**
     * @brief Authenticates the entire token before returning its original text.
     * @param token Complete signed string.
     * @param publicKey Borrowed RSA-3072 trusted public key.
     * @return Owned original text, or no value on failure.
     */
    [[nodiscard]] static std::optional<std::string> VerifyAndExtract(
        std::string_view         token,
        const Crypto::KeyObject& publicKey) noexcept;

    /**
     * @brief Authenticates a token using a trusted public PEM file.
     * @param token Complete signed string.
     * @param publicKey Trusted public SPKI PEM path.
     * @return Owned original text, or no value on failure.
     */
    [[nodiscard]] static std::optional<std::string> VerifyAndExtract(
        std::string_view token,
        const Path&      publicKey) noexcept;

    /**
     * @brief Checks both the signature and canonical message encoding.
     * @param token Complete signed string.
     * @param publicKey Borrowed RSA-3072 trusted public key.
     * @return True only for a valid signature. All errors return false.
     */
    [[nodiscard]] static bool Verify(
        std::string_view         token,
        const Crypto::KeyObject& publicKey) noexcept;

    /**
     * @brief Checks both the signature and canonical message encoding.
     * @param token Complete signed string.
     * @param publicKey Trusted public SPKI PEM path.
     * @return True only for a valid signature. All errors return false.
     */
    [[nodiscard]] static bool Verify(std::string_view token, const Path& publicKey) noexcept;

    /**
     * @brief Decodes a preview without proving authenticity. Never trust this result.
     * @param token Complete signed string.
     * @return Owned original text, or no value on failure.
     */
    [[nodiscard]] static std::optional<std::string> ExtractUnverified(
        std::string_view token) noexcept;
};

}

#endif
