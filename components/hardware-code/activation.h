/**
 * @file activation.h
 * @brief Strict hardware license verification using a pinned issuer and a live device key.
 */

#ifndef XOS_HARDWARE_CODE_ACTIVATION_H
#define XOS_HARDWARE_CODE_ACTIVATION_H

#include "hardware-code.h"

// In the installed SDK, common and hardware-code share the same include directory.
#if __has_include("../common/strings/base64.h")
#include "../common/strings/base64.h"
#else
#include "../../common/strings/base64.h"
#endif
#include "../seal/seal.h"

#include <algorithm>
#include <string>

namespace XOS::HardwareCode {

namespace Detail {

/**
 * @brief Base64url text has a unique unpadded representation suitable for copying.
 */
inline constexpr auto kAlphabet = Common::Base64Alphabet::URL_SAFE;

/**
 * @brief Character counts for the request and detached RSA signature respectively.
 */
inline constexpr std::size_t kRequestLength   = (Request{}.size() * 4 + 2) / 3;
inline constexpr std::size_t kSignatureLength = (Seal::kSignatureSize * 4 + 2) / 3;

/**
 * @brief Decodes exactly one bounded request without accepting alternate encodings.
 * @param text Borrowed application code.
 * @return Owned wire bytes or no value on malformed input.
 * @throws std::bad_alloc If the decoder cannot allocate its bounded output.
 */
[[nodiscard]] inline std::optional<Request> DecodeRequest(std::string_view text) {
    if (text.size() != kRequestLength) {
        return {};
    }

    /*
     * Preserve the original binary protocol for existing issuers.
     */
    Request    request{};
    const auto bytes = Common::DecodeBase64(text, request.size(), kAlphabet);
    if (!bytes || bytes.GetValue().size() != request.size()) {
        return {};
    }
    std::copy(bytes.GetValue().begin(), bytes.GetValue().end(), request.begin());
    return request;
}

/**
 * @brief Rebuilds a signed request with fresh local evidence without creating a key.
 * @param product Application-controlled product and entitlement namespace.
 * @param request Authenticated enrollment bytes.
 * @return True only if both local identities and key possession match.
 */
[[nodiscard]] bool MatchesDevice(std::string_view product, const Request& request) noexcept;

}

/**
 * @brief Checks an offline license once at startup or whenever the license changes.
 * @param product Fixed local product and entitlement name, never read from the license.
 * @param request Exact enrollment bytes stored with the license.
 * @param signature Raw issuer signature over the entire request.
 * @param issuer Pinned RSA-3072 public key from the application, never from the license.
 * @return False on any failure, including unavailable hardware or invalid key type.
 * @details Borrow all inputs only during this call. Retain the result in memory only.
 */
[[nodiscard]] inline bool Verify(
    std::string_view              product,
    const Request&                request,
    std::span<const std::uint8_t> signature,
    const Crypto::KeyObject&      issuer) noexcept {
    /*
     * Reject malformed and unauthenticated inputs before expensive device operations.
     */
    if (signature.size() != Seal::kSignatureSize || !IsRequestFor(product, request)) {
        return false;
    }
    try {
        return Seal::Verify(request, issuer, signature) && Detail::MatchesDevice(product, request);
    } catch (...) {
        return false;
    }
}

/**
 * @brief Generates a copyable H2 application code on the device being licensed.
 * @param product Stable application and entitlement identifier, 1 to 128 bytes.
 * @return Owned text or an empty string on any failure. May create a hardware key.
 */
[[nodiscard]] inline std::string Apply(std::string_view product) noexcept {
    try {
        /*
         * Only explicit applications can provision a new device key.
         */
        const auto request = Enroll(product);
        if (request) {
            return Common::EncodeBase64(*request, Detail::kAlphabet);
        }
    } catch (...) {
        return {};
    }
    return {};
}

/**
 * @brief Issues one self-contained activation code on a trusted signing host.
 * @param product Expected entitlement from an approved order.
 * @param application Complete application code from Apply, borrowed for this call.
 * @param privateKey Dedicated issuer key, never distributed to clients.
 * @return Owned activation text or an empty string on any failure.
 * @pre Authorize the order separately. Request formatting does not attest hardware.
 */
[[nodiscard]] inline std::string Issue(
    std::string_view         product,
    std::string_view         application,
    const Crypto::KeyObject& privateKey) noexcept {
    try {
        /*
         * Never expose a general-purpose signing primitive through this interface.
         */
        const auto request = Detail::DecodeRequest(application);
        if (!request || !IsRequestFor(product, *request)) {
            return {};
        }

        /*
         * The authenticated application travels with its signature as one token.
         */
        const auto  signature = Seal::Sign(*request, privateKey);
        std::string token;
        token.reserve(Detail::kRequestLength + 1 + Detail::kSignatureLength);
        token.append(application).push_back('.');
        token.append(Common::EncodeBase64(signature, Detail::kAlphabet));
        return token;
    } catch (...) {
        return {};
    }
}

/**
 * @brief Verifies one pasted activation code against the current hardware.
 * @param product Stable entitlement fixed by the application.
 * @param activation Complete activation text returned by Issue.
 * @param issuer Trusted RSA public key pinned by the application.
 * @return False on any error. Cache success only for the current session.
 */
[[nodiscard]] inline bool Verify(
    std::string_view         product,
    std::string_view         activation,
    const Crypto::KeyObject& issuer) noexcept {
    /*
     * Reject oversized text before any allocation or cryptographic operation.
     */
    if (activation.size() != Detail::kRequestLength + 1 + Detail::kSignatureLength ||
        activation[Detail::kRequestLength] != '.') {
        return false;
    }
    try {
        /*
         * Delegate every trust decision to the same binary verifier.
         */
        const auto request = Detail::DecodeRequest(activation.substr(0, Detail::kRequestLength));
        if (!request) {
            return false;
        }
        const auto signature = Common::DecodeBase64(
            activation.substr(Detail::kRequestLength + 1), Seal::kSignatureSize, Detail::kAlphabet);
        return signature && Verify(product, *request, signature.GetValue(), issuer);
    } catch (...) {
        return false;
    }
}
}
#endif
