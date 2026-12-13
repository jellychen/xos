/**
 * @file signed-string.cc
 * @brief Canonical Base64url framing for signed strings with a fixed version.
 */

#include "signed-string.h"

#include "../../common/strings/base64.h"
#include "key-file.h"

namespace XOS::Seal {
namespace {

/**
 * @brief Signed version prefix separating string messages from plain payloads.
 */
constexpr std::string_view kPrefix = "seal1.";

/**
 * @brief Unpadded Base64url width of the fixed 384-byte signature.
 */
constexpr std::size_t kEncodedSize = kSignatureSize / 3 * 4;

/**
 * @brief Canonical unpadded alphabet for both variable fields.
 */
constexpr auto kAlphabet = Common::Base64Alphabet::URL_SAFE;

/**
 * @brief Decodes exactly one envelope and optionally authenticates its signed prefix.
 * @param token Complete ASCII envelope without surrounding whitespace.
 * @param key Trusted public key, or null only for explicitly unverified extraction.
 * @return Owned original bytes, including empty text, or no value on any failure.
 */
[[nodiscard]] std::optional<std::string> Decode(
    std::string_view         token,
    const Crypto::KeyObject* key) noexcept {
    /*
     * The second separator has a fixed offset from the end. Extra separators
     * cannot occur in either canonical Base64url field.
     */
    if (!token.starts_with(kPrefix) || token.size() < kPrefix.size() + 1 + kEncodedSize) {
        return std::nullopt;
    }

    /*
     * The message includes the version and encoded payload, excluding the final dot.
     */
    const auto split = token.size() - kEncodedSize - 1;
    if (token[split] != '.') {
        return std::nullopt;
    }
    try {
        /*
         * Reject invalid signatures before allocating space for the decoded payload.
         */
        const auto signature =
            Common::DecodeBase64(token.substr(split + 1), kSignatureSize, kAlphabet);
        if (!signature ||
            (key && !Verify(Crypto::AsBytes(token.substr(0, split)), *key, signature.GetValue()))) {
            return std::nullopt;
        }

        /*
         * Decode strictly so even unauthenticated previews reject malformed text.
         */
        const auto encoded = token.substr(kPrefix.size(), split - kPrefix.size());
        const auto payload = Common::DecodeBase64(encoded, encoded.size(), kAlphabet);
        if (!payload) {
            return std::nullopt;
        }

        /*
         * Construct by length to preserve embedded zero bytes and empty messages.
         */
        const auto& bytes = payload.GetValue();
        if (bytes.empty()) {
            return std::string{};
        }
        return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    } catch (...) {
        return std::nullopt;
    }
}

}

/**
 * @brief Signs the version and encoded text, preserving all original bytes.
 * @param text Original bytes, possibly empty.
 * @param privateKey Borrowed RSA-3072 private key.
 * @return Owned ASCII token.
 * @throws std::exception On key, allocation or signing failure.
 */
[[nodiscard]] std::string SignedString::Sign(
    std::string_view         text,
    const Crypto::KeyObject& privateKey) {
    /*
     * Sign the exact ASCII prefix transmitted before the signature separator.
     */
    std::string message(kPrefix);
    message += Common::EncodeBase64(Crypto::AsBytes(text), kAlphabet);

    /*
     * Finish signing before appending the signature to the message.
     */
    const auto signature = XOS::Seal::Sign(Crypto::AsBytes(message), privateKey);
    message.push_back('.');
    message += Common::EncodeBase64(signature, kAlphabet);
    return message;
}

/**
 * @brief Signs a string with a PEM private key.
 * @param text Original bytes, possibly empty.
 * @param privateKey Private PKCS#8 PEM path.
 * @return Owned ASCII token.
 * @throws std::exception On key, allocation or signing failure.
 */
[[nodiscard]] std::string SignedString::Sign(std::string_view text, const Path& privateKey) {
    return Sign(text, Detail::LoadPrivate(privateKey));
}

/**
 * @brief Authenticates the entire token before returning its original text.
 * @param token Complete signed string.
 * @param publicKey Borrowed RSA-3072 trusted public key.
 * @return Owned original text, or no value on failure.
 */
[[nodiscard]] std::optional<std::string> SignedString::VerifyAndExtract(
    std::string_view         token,
    const Crypto::KeyObject& publicKey) noexcept {
    return Decode(token, &publicKey);
}

/**
 * @brief Authenticates a token using a trusted public PEM file.
 * @param token Complete signed string.
 * @param publicKey Trusted public SPKI PEM path.
 * @return Owned original text, or no value on failure.
 */
[[nodiscard]] std::optional<std::string> SignedString::VerifyAndExtract(
    std::string_view token,
    const Path&      publicKey) noexcept {
    /*
     * Unreadable or invalid keys must never enable unverified extraction.
     */
    try {
        return VerifyAndExtract(token, Detail::LoadPublic(publicKey));
    } catch (...) {
        return std::nullopt;
    }
}

/**
 * @brief Checks both the signature and canonical message encoding.
 * @param token Complete signed string.
 * @param publicKey Borrowed RSA-3072 trusted public key.
 * @return True only for a valid signature. All errors return false.
 */
[[nodiscard]] bool SignedString::Verify(
    std::string_view         token,
    const Crypto::KeyObject& publicKey) noexcept {
    return VerifyAndExtract(token, publicKey).has_value();
}

/**
 * @brief Checks both the signature and canonical message encoding.
 * @param token Complete signed string.
 * @param publicKey Trusted public SPKI PEM path.
 * @return True only for a valid signature. All errors return false.
 */
[[nodiscard]] bool SignedString::Verify(std::string_view token, const Path& publicKey) noexcept {
    return VerifyAndExtract(token, publicKey).has_value();
}

/**
 * @brief Decodes a preview without proving authenticity. Never trust this result.
 * @param token Complete signed string.
 * @return Owned original text, or no value on failure.
 */
[[nodiscard]] std::optional<std::string> SignedString::ExtractUnverified(
    std::string_view token) noexcept {
    return Decode(token, nullptr);
}

}
