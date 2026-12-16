/**
 * @file license.cc
 * @brief Verifies product-scoped Seal tokens without shipping any signing secret.
 */

#include "license.h"
#include "../settings/files.h"
#include <components/seal/signed-string.h>
#include <algorithm>
#include <cstdint>
#include <sstream>

namespace XOS::PocketFolder {

namespace {
/**
 * @brief Strip clipboard whitespace only at the edge of an opaque value.
 * @param value Borrowed user input.
 * @return Trimmed view with embedded bytes unchanged.
 */
std::string_view Trim(std::string_view value) {
    constexpr std::string_view whitespace = " \r\n\t";
    const auto                 first      = value.find_first_not_of(whitespace);
    if (first == value.npos) {
        return {};
    }
    return value.substr(first, value.find_last_not_of(whitespace) - first + 1);
}
}

/**
 * @brief Validate a store link before passing it to the desktop URL handler.
 * @param link Absolute ASCII HTTPS address.
 * @return True for an accepted public checkout address.
 */
bool IsStoreLink(std::string_view link) noexcept {
    if (!link.starts_with("https://") || link.size() > 2048 ||
        std::any_of(link.begin(), link.end(), [](unsigned char byte) {
            return byte <= 32 || byte >= 127 || byte == '\\' || byte == '"';
        })) {
        return false;
    }
    link.remove_prefix(8);
    const auto domain = link.substr(0, link.find_first_of("/?#"));
    return !domain.empty() && domain.find('.') != domain.npos && domain.front() != '.' &&
           domain.back() != '.' && domain.find("..") == domain.npos &&
           domain.find_first_not_of(
               "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.") == domain.npos;
}

/**
 * @brief Load the two independently configurable purchase destinations.
 * @param config Path to the UTF-8 store configuration.
 * @param edition Requested checkout.
 * @return Valid URL or an empty string when no destination is configured.
 */
std::string StoreLink(const std::filesystem::path& config, Edition edition) {
    if (edition == Edition::FREE) {
        return {};
    }
    const std::string_view key = edition == Edition::PLUS ? "plus_url=" : "pro_url=";
    std::istringstream     input(ReadSetting(config));
    std::string            line;
    while (std::getline(input, line)) {
        auto view = Trim(line);
        if (view.starts_with(key)) {
            const auto value = Trim(view.substr(key.size()));
            return IsStoreLink(value) ? std::string(value) : std::string{};
        }
    }
    return {};
}

/**
 * @brief Revalidate any previous activation against the trusted public key.
 * @param profile Shared application preferences.
 * @param issuer Trusted RSA public key in SPKI PEM format.
 */
License::License(Preferences& profile, std::string_view issuer)
    : issuer_(issuer), preferences_(profile), edition_(Verify(profile.Get("activation"))) {
}

/**
 * @brief Validate signature, product identifier, grant type and purchase identifier.
 * @param code Trimmed activation token.
 * @return Verified paid tier or FREE for a rejected token.
 */
Edition License::Verify(std::string_view code) const {
    if (code.empty() || code.size() > max_code_bytes_ ||
        !issuer_.starts_with("-----BEGIN PUBLIC KEY-----")) {
        return Edition::FREE;
    }

    try {
        const auto key = Crypto::CreatePublicKey(
            {reinterpret_cast<const std::uint8_t*>(issuer_.data()), issuer_.size()}, "pem", "spki");
        const auto grant = Seal::SignedString::VerifyAndExtract(code, key);
        if (!grant) {
            return Edition::FREE;
        }
        const std::string_view text      = *grant;
        const auto             separator = text.rfind('/');
        if (separator == text.npos || separator + 1 == text.size() ||
            text.size() - separator > 129 ||
            text.substr(separator + 1)
                    .find_first_not_of(
                        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") !=
                text.npos) {
            return Edition::FREE;
        }
        const auto prefix = text.substr(0, separator);
        if (prefix == "PocketFolder/v1/perpetual/plus") {
            return Edition::PLUS;
        }
        if (prefix == "PocketFolder/v1/perpetual/pro") {
            return Edition::PRO;
        }
    } catch (const std::exception&) {
        /* Crypto rejects malformed public keys with an exception. */
        return Edition::FREE;
    }
    return Edition::FREE;
}

/**
 * @brief Verify before updating the persisted license or the displayed edition.
 * @param code Pasted signed activation text.
 * @return Typed result for localized feedback.
 */
Activation License::Activate(std::string_view code) {
    if (issuer_.empty()) {
        return Activation::UNCONFIGURED;
    }
    code = Trim(code);
    if (code.size() > max_code_bytes_) {
        return Activation::TOO_LONG;
    }
    const auto edition = Verify(code);
    if (edition == Edition::FREE) {
        return Activation::INVALID;
    }
    if (edition_ == Edition::PRO && edition == Edition::PLUS) {
        return Activation::DOWNGRADE;
    }
    if (!preferences_.Put("activation", code)) {
        return Activation::SAVE_FAILED;
    }
    edition_ = edition;
    return Activation::ACCEPTED;
}

}  // namespace XOS::PocketFolder
